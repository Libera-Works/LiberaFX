#include <cstring>
#include "LbInteropInternal.h"
#include "LbInteropGpuSources.h"
#include "LbInteropThreads.h"
#include "liberafx/engine/Host/LbEffectWorld.h"

namespace liberafx::interop_detail
{
struct NativeEffectWorld final
{
    std::thread::id owner = std::this_thread::get_id();
    // #256: the thread whose hosts the world advances (its creator, the game thread); a claim moves only `owner`.
    std::thread::id hosts = std::this_thread::get_id();
    std::unique_ptr<liberafx::EffectWorld> world;
    std::vector<liberafx::EffectFrame> frames;
};
static std::unordered_map<LiberaEffectWorldHandle, NativeEffectWorld> effectWorlds;
// The tags of the worlds apart, with a lock of their own: a read-back may be given on any thread, also while a world advances.
static std::mutex readbacksMutex;
static std::unordered_map<LiberaEffectWorldHandle, std::shared_ptr<gpu::Readbacks>> worldReadbacks;
auto findReadbacks(LiberaEffectWorldHandle world) -> std::shared_ptr<gpu::Readbacks>
{
    if (world == 0) return gpu::loneReadbacks();
    const auto lock = std::lock_guard<std::mutex>(readbacksMutex);
    const auto found = worldReadbacks.find(world);
    return found == worldReadbacks.end() ? nullptr : found->second;
}
} // namespace liberafx::interop_detail
using namespace liberafx::interop_detail;
static_assert(LIBERA_FRAME_ALL_STEPS == liberafx::kLbFrameAllSteps && LIBERA_FRAME_HOLD == liberafx::kLbFrameHold &&
              LIBERA_ADVANCE_BY_MAXIMUM_SECONDS == liberafx::kLbAdvanceByMaximumSeconds);
static_assert(sizeof(LiberaEffectFrame) == 32 && offsetof(LiberaEffectFrame, result) == 24);
void stagesForgetWorld(const liberafx::EffectWorld &world); // LbInteropPlayer.cpp
auto createEffectWorld(const liberafx::EffectWorldOptions &options, LiberaEffectWorldHandle *outWorld) -> LiberaResult
{
    *outWorld = 0;
    return guarded(
        [&]() -> LiberaResult
        {
            auto owner = NativeEffectWorld{};
            const auto result = liberafx::EffectWorld::create(options, owner.world);
            if (result != liberafx::Result::Ok)
            {
                return toLiberaResult(result);
            }
            if (!nextHandle)
            {
                return LIBERA_INSUFFICIENT_WORK;
            }
            const auto handle = nextHandle++;
            {
                const auto lock = std::lock_guard<std::mutex>(readbacksMutex);
                worldReadbacks.emplace(handle, owner.world->readbacks());
            }
            effectWorlds.emplace(handle, std::move(owner));
            *outWorld = handle;
            return LIBERA_OK;
        });
}
// #233 (LbInteropBudget.cpp): the world of a handle, inside guarded (the registry lock is held); owner thread only.
auto effectWorldFind(LiberaEffectWorldHandle world, liberafx::EffectWorld *&out) -> LiberaResult
{
    out = nullptr;
    const auto found = effectWorlds.find(world);
    if (found == effectWorlds.end()) return LIBERA_INVALID_HANDLE;
    if (found->second.owner != std::this_thread::get_id()) return LIBERA_BUSY;
    out = found->second.world.get();
    return LIBERA_OK;
}
auto effectWorldStats(LiberaEffectWorldHandle world, liberafx::EffectWorldStats &out) -> LiberaResult
{
    return guarded(
        [&]() -> LiberaResult
        {
            const auto found = effectWorlds.find(world);
            if (found == effectWorlds.end()) return LIBERA_INVALID_HANDLE;
            if (found->second.owner != std::this_thread::get_id()) return LIBERA_BUSY;
            out = found->second.world->stats();
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_create(uint32_t maximumEffects, uint64_t workerThreads,
                                                     LiberaEffectWorldHandle *outWorld)
{
    if (!outWorld)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *outWorld = 0;
    auto options = liberafx::EffectWorldOptions{};
    if (maximumEffects) options.maximumEffects = maximumEffects;
    const auto threads = toThreads(0, nullptr, nullptr, workerThreads, options.threads);
    if (threads != LIBERA_OK) return threads;
    return createEffectWorld(options, outWorld);
}
int32_t LIBERA_INTEROP_CALL libera_spawnable_host_worker_safe(uint64_t handle, uint32_t *outSafe)
{
    if (!outSafe)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *outSafe = 0;
    return guardedSpawnable(
        handle,
        [&]() -> LiberaResult
        {
            *outSafe = findSpawnableHost(handle)->supportsWorkerExecution() ? 1u : 0u;
            return LIBERA_OK;
        },
        true);
}
int32_t LIBERA_INTEROP_CALL libera_spawnable_host_execution_capabilities(uint64_t handle, uint32_t *flags)
{
    if (!flags)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *flags = 0;
    return guardedSpawnable(handle,
                            [&]() -> LiberaResult
                            {
                                const auto *host = findSpawnableHost(handle);
                                *flags = (host->supportsSharedExecution() ? 1u : 0u) |
                                         (host->supportsWorkerExecution() ? 2u : 0u) |
                                         (host->supportsPoolReuse() ? 4u : 0u) |
                                         (host->supportsParallelPreparation() ? 8u : 0u);
                                return LIBERA_OK;
                            });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_pass_time(LiberaEffectWorldHandle handle, double delta, uint32_t *outLeft)
{
    if (!outLeft || !std::isfinite(delta) || delta < 0) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            const auto found = effectWorlds.find(handle);
            if (found == effectWorlds.end()) return LIBERA_INVALID_HANDLE;
            if (found->second.owner != std::this_thread::get_id()) return LIBERA_BUSY;
            *outLeft = found->second.world->passTime(delta) ? 1u : 0u;
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_advance(LiberaEffectWorldHandle handle, LiberaEffectFrame *frames,
                                                      uint32_t count, double worldDelta)
{
    if (!frames && count)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guarded(
        [&]() -> LiberaResult
        {
            const auto found = effectWorlds.find(handle);
            if (found == effectWorlds.end())
            {
                return LIBERA_INVALID_HANDLE;
            }
            auto &owner = found->second;
            if (owner.owner != std::this_thread::get_id())
            {
                return LIBERA_BUSY;
            }
            if (count > owner.world->stats().maximumEffects)
            {
                return LIBERA_INSUFFICIENT_WORK;
            }
            if (owner.frames.size() < count) owner.frames.resize(count);
            for (auto index = 0u; index < count; ++index)
            {
                // The hosts belong to the game thread (owner.hosts), also while a task that claimed the world advances.
                const auto hostEntry = spawnableHosts.find(frames[index].host);
                if (hostEntry == spawnableHosts.end()) return LIBERA_INVALID_HANDLE;
                if (hostEntry->second.ownerThread != owner.hosts) return LIBERA_BUSY;
                auto *host = hostEntry->second.get();
                auto &wrapper = hostEntry->second;
#if defined(_WIN32)
                if (wrapper.debug)
                {
                    return LIBERA_BUSY;
                }
#else
                (void)wrapper;
#endif
                owner.frames[index] = {host, frames[index].time, frames[index].delta, liberafx::Result::NotReady,
                                       frames[index].flags};
            }
            const auto result = owner.world->advance(owner.frames.data(), count, worldDelta);
            if (result != liberafx::Result::Ok)
            {
                return toLiberaResult(result);
            }
            for (auto index = 0u; index < count; ++index)
            {
                frames[index].result = toLiberaResult(owner.frames[index].result);
            }
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_claim_owner_thread(LiberaEffectWorldHandle handle)
{
    return guarded(
        [&]() -> LiberaResult
        {
            const auto found = effectWorlds.find(handle);
            if (found == effectWorlds.end()) return LIBERA_INVALID_HANDLE;
            const auto result = found->second.world->claimOwnerThread();
            if (result != liberafx::Result::Ok) return toLiberaResult(result);
            found->second.owner = std::this_thread::get_id();
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_release(LiberaEffectWorldHandle handle)
{
    return guarded(
        [&]() -> LiberaResult
        {
            const auto found = effectWorlds.find(handle);
            if (found == effectWorlds.end())
            {
                return LIBERA_INVALID_HANDLE;
            }
            if (found->second.owner != std::this_thread::get_id())
            {
                return LIBERA_BUSY;
            }
            stagesForgetWorld(*found->second.world);
            {
                const auto lock = std::lock_guard<std::mutex>(readbacksMutex);
                worldReadbacks.erase(handle);
            }
            effectWorlds.erase(found);
            return LIBERA_OK;
        });
}

static_assert(sizeof(LiberaExternalFieldShape) == 192 && sizeof(LiberaFieldQueryResult) == 104 && sizeof(LiberaFieldPhysicsEvent) == 80);
namespace interop_effect_world_detail
{
// The owner-thread world for a handle, or the error to return.
LiberaResult ownedWorld(LiberaEffectWorldHandle handle, NativeEffectWorld *&out)
{
    const auto found = effectWorlds.find(handle);
    if (found == effectWorlds.end()) return LIBERA_INVALID_HANDLE;
    if (found->second.owner != std::this_thread::get_id()) return LIBERA_BUSY;
    out = &found->second;
    return LIBERA_OK;
}
liberafx::CoordinateBasis basisOf(const LiberaCoordinateBasis &basis)
{
    return {{basis.axisX, basis.axisY, basis.axisZ}, basis.unitsPerMetre};
}
} // namespace interop_effect_world_detail
using namespace interop_effect_world_detail;
template <typename Place> // place: (world, shape, basis)
static int32_t setExternalShape(LiberaEffectWorldHandle handle, const Place &place,
                                const LiberaExternalFieldShape *shape,
                                const LiberaCoordinateBasis *basis,
                                const LiberaSpawnableHostHandle *ignoredHosts,
                                uint32_t ignoredHostCount)
{
    if (!shape || !basis || shape->reserved || ignoredHostCount > liberafx::kLbMaxIgnoredEffects ||
        (ignoredHostCount && !ignoredHosts))
        return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            auto native = liberafx::ExternalFieldShape{};
            native.type = static_cast<std::uint8_t>(shape->type > 255 ? 255 : shape->type);
            for (auto k = 0; k < 3; ++k)
            {
                native.center[k] = shape->center[k];
                native.extent[k] = shape->extent[k];
                native.velocity[k] = shape->velocity[k];
                for (auto axis = 0; axis < 3; ++axis) native.axes[axis][k] = shape->axes[axis * 3 + k];
            }
            native.strength = shape->strength;
            for (auto k = 0; k < 4; ++k) native.channels[k] = shape->channels[k];
            // #100: Ignored effects, by live host handle (any thread's host: only its address is kept).
            const liberafx::SpawnableHost *ignored[liberafx::kLbMaxIgnoredEffects]{};
            for (auto i = 0u; i < ignoredHostCount; ++i)
            {
                ignored[i] = findSpawnableHost(ignoredHosts[i]);
                if (!ignored[i]) return LIBERA_INVALID_HANDLE;
            }
            native.ignoredEffects = ignored;
            native.ignoredEffectCount = ignoredHostCount;
            return toLiberaResult(place(*owner->world, native, basisOf(*basis)));
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_set_external_shape(
    LiberaEffectWorldHandle handle, uint64_t id, const char *const *tags, uint32_t tagCount, const LiberaExternalFieldShape *shape,
    const LiberaCoordinateBasis *basis, const LiberaSpawnableHostHandle *ignoredHosts, uint32_t ignoredHostCount)
{
    return setExternalShape(
        handle, [&](liberafx::EffectWorld &world, const liberafx::ExternalFieldShape &native, const liberafx::CoordinateBasis &from)
        { return world.setExternalShape(id, tags, tagCount, native, from); },
        shape, basis, ignoredHosts, ignoredHostCount);
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_set_external_shape_by_id(
    LiberaEffectWorldHandle handle, uint64_t id, const uint64_t *tags, uint32_t tagCount, const LiberaExternalFieldShape *shape,
    const LiberaCoordinateBasis *basis, const LiberaSpawnableHostHandle *ignoredHosts, uint32_t ignoredHostCount)
{
    auto numbers = NameNumbers{};
    if (!numbers.read(tags, tagCount)) return LIBERA_INVALID_ARGUMENT;
    return setExternalShape(
        handle, [&](liberafx::EffectWorld &world, const liberafx::ExternalFieldShape &native, const liberafx::CoordinateBasis &from)
        { return world.setExternalShape(id, numbers.names(), native, from); },
        shape, basis, ignoredHosts, ignoredHostCount);
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_set_scene_depth(LiberaEffectWorldHandle handle,
                                                              const LiberaSceneDepthImage *image,
                                                              const LiberaCoordinateBasis *basis)
{
    if (!image || !basis) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            auto native = liberafx::SceneDepthImage{};
            for (auto k = 0; k < 16; ++k) native.cameraTransform[k] = image->cameraTransform[k];
            native.p00 = image->p00;
            native.p11 = image->p11;
            native.width = image->width;
            native.height = image->height;
            native.depth = image->depth;
            return toLiberaResult(owner->world->setSceneDepth(native, basisOf(*basis)));
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_set_shared_points(LiberaEffectWorldHandle handle, uint64_t publisher,
                                                                const char *name, const double *positions,
                                                                const uint64_t *ids, uint32_t count,
                                                                const char *const *attributeNames, uint32_t attributeCount,
                                                                const float *values, const LiberaCoordinateBasis *basis)
{
    if (!name || !basis) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            return toLiberaResult(owner->world->setSharedPoints(publisher, name, positions, ids, count, attributeNames,
                                                                attributeCount, values, basisOf(*basis)));
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_set_shared_points_by_id(LiberaEffectWorldHandle handle, uint64_t publisher,
                                                                      uint64_t name, const double *positions, const uint64_t *ids,
                                                                      uint32_t count, const uint64_t *attributes,
                                                                      uint32_t attributeCount, const float *values,
                                                                      const LiberaCoordinateBasis *basis)
{
    auto attributeNames = NameNumbers{};
    if (!basis || !attributeNames.read(attributes, attributeCount)) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            return toLiberaResult(owner->world->setSharedPoints(publisher, liberafx::NameId::of(name), positions, ids, count,
                                                                attributeNames.names(), values, basisOf(*basis)));
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_remove_shared_point_publisher(LiberaEffectWorldHandle handle, uint64_t publisher)
{
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            return toLiberaResult(owner->world->removeSharedPointPublisher(publisher));
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_set_shared_point_schema(LiberaEffectWorldHandle handle, const char *name,
                                                                     const char *const *attributeNames,
                                                                     uint32_t attributeCount, uint32_t explicitSchema)
{
    if (!name || explicitSchema > 1) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            return toLiberaResult(owner->world->setSharedPointSchema(name, attributeNames, attributeCount, explicitSchema != 0));
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_shared_point_stats(LiberaEffectWorldHandle handle, const char *name,
                                                                LiberaSharedPointStats *stats)
{
    if (!name || !stats || stats->structSize < sizeof(uint32_t)) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            auto native = liberafx::shared_points::NameStats{};
            if (const auto result = owner->world->sharedPointStats(name, native); result != liberafx::Result::Ok)
                return toLiberaResult(result);
            auto out = LiberaSharedPointStats{};
            out.structSize = stats->structSize < sizeof(out) ? stats->structSize : static_cast<uint32_t>(sizeof(out));
            out.explicitSchema = native.explicitSchema ? 1 : 0;
            out.publishers = native.publishers;
            out.points = native.points;
            out.rejectedPublishers = native.rejectedPublishers;
            out.droppedPoints = native.droppedPoints;
            out.missingAttributes = native.missingAttributes;
            out.readers = native.readers;
            std::memcpy(stats, &out, out.structSize);
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_dangling_shared_reads(LiberaEffectWorldHandle handle, uint32_t *count)
{
    if (!count) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            auto native = std::size_t{};
            if (const auto result = owner->world->danglingSharedReads(native); result != liberafx::Result::Ok)
                return toLiberaResult(result);
            *count = static_cast<uint32_t>(native);
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_dangling_shared_read(LiberaEffectWorldHandle handle, uint32_t index,
                                                                    char *name, uint32_t capacity, uint32_t *length)
{
    if (!length || (capacity && !name)) return LIBERA_INVALID_ARGUMENT;
    *length = 0;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            auto native = std::size_t{};
            if (const auto result = owner->world->danglingSharedRead(index, name, capacity, native); result != liberafx::Result::Ok)
                return toLiberaResult(result);
            *length = static_cast<uint32_t>(native);
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_remove_external_shape(LiberaEffectWorldHandle handle, uint64_t id)
{
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto result = ownedWorld(handle, owner); result != LIBERA_OK) return result;
            return toLiberaResult(owner->world->removeExternalShape(id));
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_set_field_origin(LiberaEffectWorldHandle handle, const double position[3],
                                                               const LiberaCoordinateBasis *basis)
{
    if (!position || !basis) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto status = ownedWorld(handle, owner); status != LIBERA_OK) return status;
            return toLiberaResult(owner->world->setFieldOrigin(position, basisOf(*basis)));
        });
}

int32_t LIBERA_INTEROP_CALL libera_effect_world_set_scene(LiberaEffectWorldHandle handle, uint64_t scene)
{
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto status = ownedWorld(handle, owner); status != LIBERA_OK) return status;
            owner->world->setScene(scene);
            return LIBERA_OK;
        });
}

int32_t LIBERA_INTEROP_CALL libera_effect_world_get_field_origin(LiberaEffectWorldHandle handle,
                                                               const LiberaCoordinateBasis *basis, double position[3])
{
    if (!position || !basis) return LIBERA_INVALID_ARGUMENT;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto status = ownedWorld(handle, owner); status != LIBERA_OK) return status;
            return toLiberaResult(owner->world->fieldOrigin(position, basisOf(*basis)));
        });
}

template <typename Query> // query: (world, basis, sample)
static int32_t queryFields(LiberaEffectWorldHandle handle, const Query &query, uint32_t mode, uint32_t combine,
                           const double position[3], const LiberaCoordinateBasis *basis, LiberaFieldQueryResult *result)
{
    if (!position || !basis || !result || mode > 2 || combine > 2) return LIBERA_INVALID_ARGUMENT;
    *result = {};
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto status = ownedWorld(handle, owner); status != LIBERA_OK) return status;
            auto sample = liberafx::FieldQueryResult{};
            const auto status = query(*owner->world, basisOf(*basis), sample);
            if (status != liberafx::Result::Ok) return toLiberaResult(status);
            *result = {sample.influence, sample.inside, sample.distance, sample.count,
                       {sample.direction[0], sample.direction[1], sample.direction[2]},
                       {sample.nearest[0], sample.nearest[1], sample.nearest[2]},
                       {sample.force[0], sample.force[1], sample.force[2]}};
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_query_fields(
    LiberaEffectWorldHandle handle, const char *const *tags, uint32_t tagCount, uint32_t mode, uint32_t combine, const double position[3],
    const LiberaCoordinateBasis *basis, LiberaFieldQueryResult *result)
{
    return queryFields(
        handle, [&](const liberafx::EffectWorld &world, const liberafx::CoordinateBasis &from, liberafx::FieldQueryResult &sample)
        { return world.queryFields(tags, tagCount, static_cast<std::uint8_t>(mode), static_cast<std::uint8_t>(combine), position, from, sample); },
        mode, combine, position, basis, result);
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_query_fields_by_id(
    LiberaEffectWorldHandle handle, const uint64_t *tags, uint32_t tagCount, uint32_t mode, uint32_t combine, const double position[3],
    const LiberaCoordinateBasis *basis, LiberaFieldQueryResult *result)
{
    auto numbers = NameNumbers{};
    if (!numbers.read(tags, tagCount)) return LIBERA_INVALID_ARGUMENT;
    return queryFields(
        handle, [&](const liberafx::EffectWorld &world, const liberafx::CoordinateBasis &from, liberafx::FieldQueryResult &sample)
        { return world.queryFields(numbers.names(), static_cast<std::uint8_t>(mode), static_cast<std::uint8_t>(combine), position, from, sample); },
        mode, combine, position, basis, result);
}
int32_t LIBERA_INTEROP_CALL libera_effect_world_physics_events(LiberaEffectWorldHandle handle, const LiberaCoordinateBasis *basis,
                                                             LiberaFieldPhysicsEvent *events, uint32_t capacity,
                                                             uint32_t *outCount)
{
    if (!basis || !outCount || (capacity && !events)) return LIBERA_INVALID_ARGUMENT;
    *outCount = 0;
    return guarded(
        [&]() -> LiberaResult
        {
            auto *owner = static_cast<NativeEffectWorld *>(nullptr);
            if (const auto status = ownedWorld(handle, owner); status != LIBERA_OK) return status;
            const auto convention = basisOf(*basis);
            if (!liberafx::validCoordinateBasis(convention)) return LIBERA_INVALID_ARGUMENT;
            auto native = std::vector<liberafx::FieldPhysicsEvent>(capacity);
            const auto total = owner->world->physicsEvents(native.data(), capacity, convention);
            for (std::size_t i = 0; i < std::min<std::size_t>(capacity, total); ++i)
            {
                const auto &e = native[i];
                events[i] = {{e.position[0], e.position[1], e.position[2]}, {e.direction[0], e.direction[1], e.direction[2]},
                             e.radius, e.strength, e.forceMode, e.impulse ? 1u : 0u, e.speed};
            }
            *outCount = static_cast<uint32_t>(total);
            return LIBERA_OK;
        });
}
int32_t LIBERA_INTEROP_CALL libera_field_push(const LiberaFieldPhysicsEvent *event, const double *body, double *velocity)
{
    if (!event || !body || !velocity || event->forceMode > 2) return LIBERA_INVALID_ARGUMENT;
    auto native = liberafx::FieldPhysicsEvent{};
    std::copy_n(event->position, 3, native.position);
    std::copy_n(event->direction, 3, native.direction);
    native.radius = event->radius;
    native.forceMode = static_cast<std::uint8_t>(event->forceMode);
    native.speed = event->speed;
    liberafx::fieldPush(native, body, velocity);
    return LIBERA_OK;
}
