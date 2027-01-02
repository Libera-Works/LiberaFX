#pragma once
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Gpu/LbReadbacks.h"
#include "liberafx/engine/Host/LbEffectBudget.h"
#include "liberafx/engine/PointSets/LbSharedPointSets.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbThreads.h"
#include "liberafx/engine/Math/LbSharedName.h"

namespace liberafx
{
struct GlobalGameIoReader;
// #251 (thread-provider.md §6a): the order the parallel phase takes effects in. Results never depend on it.
enum class EffectSchedule : std::uint8_t
{
    Adaptive, // longest first by measured advance time (EWMA); the work estimate until an effect is measured
    Static,   // longest first by the work estimate only
    None,     // frame order
};
// The most effects that one world steps together (EffectWorldOptions::maximumEffects). The others step one after another (LbStage.h).
inline constexpr std::size_t kLbMaxWorldEffects = 65536;
struct EffectWorldOptions final
{
    std::size_t maximumEffects = 1024;
    // #251 (docs/design/thread-provider.md): the game's threads. Unset = every effect on the calling thread; LIBERA FX
    // never starts threads of its own. Small effects run one per task of one parallel-for; a big effect runs alone
    // with these threads as its systems' lanes, so the two never nest.
    Threads threads{};
    // Below this total work estimate a frame stays on the calling thread (waking threads would cost more). Zero
    // forces the parallel-for (tests).
    std::size_t minimumParallelWork = 2048;
    // An effect with at least this work estimate (about its live CPU particles) runs alone with the threads as its
    // systems' lanes instead of as one task of the parallel phase.
    std::size_t bigEffectWork = 2048;
    EffectSchedule schedule = EffectSchedule::Adaptive;
};
// #290 (docs/design/game-api.md 2.5): EffectFrame::flags for an effect the game advances by hand, at most one of them.
// AllSteps: SpawnableHost::advanceBy(delta), time is not read. Hold: no simulation and neither time nor delta is read;
// World Fields stay published and owner-attached draws follow.
inline constexpr std::uint32_t kLbFrameAllSteps = 1, kLbFrameHold = 2;
struct EffectFrame final
{
    SpawnableHost *host = nullptr;
    double time = 0, delta = 0;
    Result result = Result::NotReady;
    std::uint32_t flags = 0;
    std::uint64_t scene = 0; // #386: the engine scene the effect is in (setViews); 0: every view counts
};
// World Field glue (world-layers.md §8), all in the host's coordinates (basis).
// W7a: a shape the engine registers (Libera Field Source). axes are unit vectors.
// #100 (actor-field.md): strength multiplies the reader's push strength; channels are
// four values the readers get from the nearest shape; the listed effect instances never
// see the shape (at most 64, no null entries).
struct ExternalFieldShape final
{
    std::uint8_t type = 0; // 0 sphere (extent[0] = radius), 1 capsule (extent[0] = radius,
                           // extent[2] = half length along axes[2]), 2 box (half size per axis)
    double center[3]{};
    double axes[3][3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    double extent[3]{};
    double velocity[3]{};
    double strength = 1;
    double channels[4]{};
    const SpawnableHost *const *ignoredEffects = nullptr;
    std::size_t ignoredEffectCount = 0;
};
inline constexpr std::size_t kLbMaxIgnoredEffects = 64;
// W7b: published Fields read at a position (Libera Field Receiver).
struct FieldQueryResult final
{
    double influence = 0, inside = 0, distance = 0, count = 0;
    double direction[3]{}, nearest[3]{}, force[3]{};
};
// §8 part 3: a published Field with physics. forceMode 0 attract (toward position),
// 1 along direction, 2 vortex around direction. impulse: one instant push
// (velocity change of strength); otherwise an acceleration of strength this frame.
struct FieldPhysicsEvent final
{
    double position[3]{}, direction[3]{};
    double radius = 0, strength = 0;
    std::uint8_t forceMode = 0;
    bool impulse = false;
    double speed = 0; // of this frame, at the position: strength, times the seconds of the frame unless it is one push
    const SpawnableHost *host = nullptr; // whose Field it is, for an engine with several spaces
};
// What the event adds to the velocity of a body in this frame, in host units a second, whatever the body weighs: full at the
// position of the event, nothing at the radius. body: its centre of mass, in host coordinates.
LIBERA_RUNTIME_CORE_API void fieldPush(const FieldPhysicsEvent &event, const double body[3], double velocity[3]) noexcept;
// #175 CPU scene-depth collision (collide-shapes.md): the camera's linear depth, which Collide Scene Depth reads.
// cameraTransform: row-major, column vectors (Right, Up, Forward, Position) in host axes and units; p00 / p11 the
// projection's [0][0] and [1][1] (1 / tan of the half angles), both negated for a camera
// without perspective (-2 / width and -2 / height of its view in host units). depth: width x height values, row 0 at the top, the
// distance along Forward in host units, 0 where nothing was drawn. Engines hand it one frame late (a readback).
struct SceneDepthImage final
{
    double cameraTransform[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    double p00 = 0, p11 = 0;
    std::uint32_t width = 0, height = 0;
    const float *depth = nullptr;
};
inline constexpr std::uint32_t kLbMaxSceneDepthSide = 1024;
struct EffectWorldStats final
{
    std::size_t maximumEffects = 0, workers = 0, lastEffects = 0, lastExecutingLanes = 0;
    // #251: effects of the last advance run in the parallel phase, alone with lanes (big), and on the owner thread.
    std::size_t lastParallelEffects = 0, lastBigEffects = 0, lastOwnerEffects = 0;
    // #251: wall time of each phase of the last advance, in seconds (statistics only, never used for results).
    double lastParallelSeconds = 0, lastBigSeconds = 0, lastOwnerSeconds = 0;
};
// One bounded simulation executor shared by all instances in an engine world.
// Gather inputs first on the engine thread, advance, then publish render data.
// Synchronous join is the publication/Stop boundary; no worker survives a frame.
// Independent hosts run on workers only when all used callbacks opt in. Unknown
// or owner-affine callbacks execute on the owner after joining the worker phase.
// Debug-hooked/busy hosts are rejected before any entry executes.
class LIBERA_RUNTIME_CORE_API EffectWorld final
{
  public:
    static Result create(const EffectWorldOptions &, std::unique_ptr<EffectWorld> &out) noexcept;
    ~EffectWorld();
    EffectWorld(const EffectWorld &) = delete;
    EffectWorld &operator=(const EffectWorld &) = delete;
    // Preflight all entries before executing any; reject duplicates and overflow.
    // Individual execution failures are reported in each frame's result.
    // worldDelta: this frame's seconds, by which the world's Fields age (Linger).
    // InvalidArgument also when a rehearsal (SpawnableHostOptions::rehearsal) is to play in a world that has advanced an effect of the
    // game, or the other way round, or both at once: a rehearsal plays in a world of its own, where the game cannot feel it.
    Result advance(EffectFrame *frames, std::size_t count, double worldDelta) noexcept;
    // #233 budget and significance (docs/design/quality-lod.md §8.3). Owner thread, between advances.
    // setViews: the positions of this frame's views (cameras), count x 3 in host coordinates (the same as
    // SpawnableHost::hostOrigin); at most kLbMaxBudgetViews; count 0 clears (every distance is then 0).
    // #386 scenes: per view the engine scene it shows, for an engine whose world covers several (Godot's World3D): a
    // frame with a scene is measured to the views of that scene and of scene 0 only (none: infinitely far). Null: 0.
    // setBudget: the limits of each quality tier (count 5, Low .. Cinematic; count 0 removes the budget). The world
    // uses the tier of the first host of an advance (one tier per world). budgetUsage: the last decision's totals.
    Result setViews(const double *positions, std::size_t count, const std::uint64_t *scenes = nullptr) noexcept;
    Result setBudget(const BudgetTable *tiers, std::size_t count) noexcept;
    // #647 another EffectWorldOptions::maximumEffects, owner thread, between advances; 0: the one the world was made with.
    Result setMaximumEffects(std::size_t count) noexcept;
    BudgetUsage budgetUsage() const noexcept;
    // One budget group of the last decision (index < budgetUsage().groups; else InvalidArgument).
    Result budgetGroupUsage(std::size_t index, BudgetGroupUsage &out) const noexcept;
    EffectWorldStats stats() const noexcept;
    // Foundation 2: where the engine gives back what the read-backs of this world's lists brought (LbReadbacks.h): give from any thread. It may
    // outlive the world, which closes it: its sources get no tag any more and are made anew for another world. A host that no world advances uses gpu::loneReadbacks.
    auto readbacks() const noexcept -> const std::shared_ptr<gpu::Readbacks>&;
    // #290: the Global Game I/O every effect of this world reads and sends to; null: none, and the effects go back to
    // their packages' values. Several worlds may share one. Owner thread, between advances.
    Result setGlobalGameIo(std::shared_ptr<GlobalGameIo> globals) noexcept;
    const GlobalGameIo* globalGameIo() const noexcept;
    // A frame of the game in which no effect advances: its global Signals pass by unheard, as they do for a paused effect.
    // Without this an effect that starts later hears them. Owner thread, between advances.
    void skipGlobalSignals() noexcept;
    // #562: a frame of the game (delta seconds) in which no effect advances. The Fields of the last advance are gone, and the lingering
    // wind ages. False: no wind is left, so the next such frame has nothing to do until an effect advances. Owner thread.
    bool passTime(double delta) noexcept;
    // #289 (docs/design/instance-tags-and-time.md): game-tag operations on the instances this world keeps: every host it
    // advanced, until the host is released to a pool or destroyed. Owner thread, between advances. findByGameTags
    // writes up to capacity hosts and sets count to every match. applyGameTagOperation acts on the hosts that match
    // now (later instances are not affected); signal is the Stop's Signal name (null or empty: kill).
    Result findByGameTags(const GameTagQuery &query, SpawnableHost **hosts, std::size_t capacity,
                          std::size_t &count) const noexcept;
    Result applyGameTagOperation(const GameTagQuery &query, GameTagOperation operation, NameId signal,
                                 GameTagOperationResult &out) noexcept;
    // The instances the world keeps (statistics and tests).
    std::size_t instanceCount() const noexcept;
    // SpawnableHost use only: a host that is released or destroyed leaves the world.
    void forgetInstance(SpawnableHost *host) noexcept;
    GlobalGameIoReader *globalReader() const noexcept; // null: the world has no Global Game I/O
    // #256 async advance: the calling thread becomes the owner (Busy during an advance). An engine that advances on a
    // task claims the world on the task before advance and back on its game thread before it touches the world again;
    // the engine orders the two (the task's start and its wait). Hosts that do not support worker execution run their
    // callbacks on the owner, so advance a frame with any of them on the game thread.
    Result claimOwnerThread() noexcept;
    // Owner thread, between advances. Shapes stay until removed; the next advance
    // collects them. Tags use the hierarchical Libera tag form.
    Result setExternalShape(std::uint64_t id, const char *const *tags, std::size_t tagCount, const ExternalFieldShape &shape,
                            const CoordinateBasis &basis) noexcept;
    // #593: the same with the numbers of the tags (sharedName), for a call of every frame. InvalidArgument for a number that
    // no text was registered for.
    Result setExternalShape(std::uint64_t id, SharedNames tags, const ExternalFieldShape &shape, const CoordinateBasis &basis) noexcept;
    Result removeExternalShape(std::uint64_t id) noexcept;
    // #175: copies the image; the next advances use it until it is replaced. width or height 0 clears it. Each side
    // at most kLbMaxSceneDepthSide; depth values finite and >= 0.
    Result setSceneDepth(const SceneDepthImage &image, const CoordinateBasis &basis) noexcept;
    // #144 stage 5: the World Field origin F, host coordinates. Effects exchange Field data relative to F (each
    // crosses with its own origin O - F, in double), so effects far from each other's origins still meet exactly.
    // Unset, F is the first effect's origin at the first advance. Moving F clears the lingering wind.
    Result setFieldOrigin(const double position[3], const CoordinateBasis &basis) noexcept;
    Result fieldOrigin(double position[3], const CoordinateBasis &basis) const noexcept;
    // Forgets the lingering wind, for a preview that starts over in a world it shares (#187). Owner thread, between advances.
    void clearLingeringWind() noexcept;
    // #647 the scene of the game that the next frame belongs to, by a number of the engine; 0: it has none now. In another scene
    // than before the lingering wind is gone.
    void setScene(std::uint64_t scene) noexcept;
    // Owner thread, between advances: what the last advance published.
    // mode 0 any tag, 1 all tags, 2 none; combine 0 add, 1 max, 2 min.
    Result queryFields(const char *const *tags, std::size_t tagCount, std::uint8_t mode, std::uint8_t combine,
                       const double position[3], const CoordinateBasis &basis, FieldQueryResult &out) const noexcept;
    Result queryFields(SharedNames tags, std::uint8_t mode, std::uint8_t combine, const double position[3],
                       const CoordinateBasis &basis, FieldQueryResult &out) const noexcept;
    std::size_t physicsEvents(FieldPhysicsEvent *out, std::size_t capacity, const CoordinateBasis &basis) const noexcept;
    // #201 Shared Point Sets (docs/design/shared-point-sets.md). Owner thread, between advances; the next advance hands
    // every effect that reads `name` the points of all its publishers. positions: count x 3 in host coordinates (basis);
    // ids: one stable id a point (unique within the call); attributeNames: up to 15 names, values:
    // count x attributeCount x 4 floats. The reserved name "Alive" may be added: a point whose value is 0 is absent now, but
    // keeps its place (its last position, Alive 0), so the points after it do not move up (#374). count 0 removes the publisher from the name. A publisher whose attribute names
    // do not match the name's schema is kept but not merged (InvalidValueType; counted in sharedPointStats).
    Result setSharedPoints(std::uint64_t publisher, const char *name, const double *positions, const std::uint64_t *ids,
                           std::size_t count, const char *const *attributeNames, std::size_t attributeCount,
                           const float *values, const CoordinateBasis &basis) noexcept;
    // #593: the same with numbers of shared names (LbSharedName.h), without a lock for a name that the world knows. No name:
    // nothing happens.
    Result setSharedPoints(std::uint64_t publisher, NameId name, const double *positions, const std::uint64_t *ids,
                           std::size_t count, SharedNames attributeNames, const float *values,
                           const CoordinateBasis &basis) noexcept;
    // Removes a publisher from every name (an engine component that is destroyed).
    Result removeSharedPointPublisher(std::uint64_t publisher) noexcept;
    // Fixes a name's attribute names (the project registry); explicitSchema false hands it back to the first publisher.
    Result setSharedPointSchema(const char *name, const char *const *attributeNames, std::size_t attributeCount,
                                bool explicitSchema) noexcept;
    Result sharedPointStats(const char *name, shared_points::NameStats &out) const noexcept;
    // #203 stage C (dependency-graph.md §6): dangling reads, the shared names effects read at the last advance that no
    // accepted publisher fills, in name order. count is how many there are; name(index) copies one (UTF-8, NUL-ended,
    // truncated to capacity - 1 bytes; length is the full byte length). Owner thread, between advances.
    Result danglingSharedReads(std::size_t &count) const noexcept;
    Result danglingSharedRead(std::size_t index, char *name, std::size_t capacity, std::size_t &length) const noexcept;

  private:
    struct Impl;
    explicit EffectWorld(std::unique_ptr<Impl>) noexcept;
    std::unique_ptr<Impl> impl_;
};
} // namespace liberafx
