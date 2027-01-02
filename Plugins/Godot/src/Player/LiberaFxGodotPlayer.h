// LiberaFxEffect (the node a user places: it plays a package) and the shared effect world that advances
// all effects in one frame. What plays, when it ends and what the game is told is Core's (#574, LbPlayer.h, LbStage.h). Methods: LiberaFxGodotPlayer.cpp (playback), LiberaFxGodotPlayerState.cpp
// (#290: the package, play / finish / stop and the states),
// LiberaFxGodotPlayerGameIo.cpp, LiberaFxGodotPlayerBindings.cpp, LiberaFxGodotPlayerTestHooks.cpp.
#pragma once
#include <chrono>
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "liberafx/engine/Host/LbGameCall.h"
#include "liberafx/engine/Host/LbProjectNodes.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Host/LbStage.h"
#include <optional>
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "LiberaFxGodotGameValue.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotHostInputs.h"
#include "LiberaFxGodotFluid2D.h"
#include "LiberaFxGodotSceneDepth.h"
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/gdvirtual.gen.inc>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <map>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace liberafx::godot_adapter {
struct PreparedDraws;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
// #257: where a frame's time goes with many players (ms, summed since the last _test_span_times): every player's own
// frame inputs (process: camera, owner, quality, point poses), its queueing into the shared world (queue), the shared
// world's advance (world), and the work after it per player (complete, of which the renderer's hand-off is render).
struct SpanTimes final { double process = 0, queue = 0, world = 0, complete = 0, render = 0; std::int64_t frames = 0; };
inline SpanTimes& spanTimes() { static SpanTimes times; return times; }
struct SpanTimer final {
    double& into;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ~SpanTimer() { into += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); }
};
#endif

using godot::Node;
using godot::Array;
using godot::Dictionary;
using godot::Camera3D;
using godot::NodePath;
using godot::PackedByteArray;
using godot::PackedFloat64Array;
using godot::String;
using godot::Thread;
using godot::Mesh;
using godot::Ref;
using godot::Texture2D;
using liberafx::NamedIoEvent;
using liberafx::NamedIoKind;
using liberafx::SpawnableHost;
using liberafx::SpawnableHostOptions;
using liberafx::SpawnablePackage;

// #88: the project setting LiberaFxEffect.topology_backend = -1 follows (0 Parent, 1 ComputeOnly).
inline constexpr auto kLbTopologyBackendSetting = "libera_fx/runtime/topology_backend";

struct PlayedPackage; // LiberaFxGodotAssetOverride.h
class LiberaFxEffect;
class LiberaFxGameIoEvent; // LiberaFxGodotGameIoEvent.h
// LiberaFieldSource / LiberaFieldReceiver (LiberaFxGodotFieldNodes.cpp).
void registerFieldNodes();
void registerGameTagClasses(); // #289 LiberaGameTags (LiberaFxGodotPlayerGameTags.cpp)
void registerPointSourceNodes();
// #203 stage C / #217: logs a package's dependency table the first time this process plays it, and warns about each
// unresolved hard dependency (LiberaFxGodotPackageDependencies.cpp).
void reportPackageDependencies(const SpawnablePackage& package, const std::uint8_t* bytes, std::size_t count);
// #217: the unresolved hard dependencies of a package's table, one line each (empty when all are there).
godot::PackedStringArray checkPackageDependencies(const SpawnablePackage& package);
class LiberaSharedEffectWorld;
// A Field Source of the engine: it gives its shapes to the world each time before effects step, in a frame and by hand.
struct FieldShapes {
    virtual ~FieldShapes() = default;
    virtual void publish(LiberaSharedEffectWorld& shared) = 0;
};
class LiberaSharedEffectWorld final : public Node {
    GDCLASS(LiberaSharedEffectWorld, Node)
    std::unique_ptr<EffectWorld> world_;
    std::shared_ptr<GlobalGameIo> globals_;
    bool ensure_world();
    std::vector<uint64_t> leftTree_;
    uint64_t processedFrame_ = UINT64_MAX; // the last process frame _process ran in
    void askLeftTree();
    double largestDelta_ = -1; // of the effects that advance in this frame; negative: none
    // Steps 3 to 7 of a frame (docs/design/playback-object.md §3): the inputs of these players, the advance, their drawing, and
    // the events. The first refusal of one of them. byFrame: nobody waits for it, so a refusal is said in the log.
    int run(StageItem* items, std::size_t count, bool byFrame);
    // World Field glue (world-layers.md §8): the effects' coordinates, taken from the players that advance.
    CoordinateBasis basis_ = CoordinateBasis::godot();
    bool mixedBasisWarned_ = false; // #162: one world = one basis
    bool stepsFailed_ = false;      // a step batch of the GPU particles: said once, until one runs again
    bool steppedByCaller_ = false;  // #562: the last effects were stepped by advance_now, which has its own time
    // #233 (LiberaFxGodotPlayerBudget.cpp): the state of the game's profile that the budget came from, and the views.
    uint64_t budgetRevision_ = 0;
    bool budgeted_ = false; // that profile limits something
    // True: more than one viewport draws, so the frames need their scene (sceneOf).
    auto beforeBudget(LiberaFxEffect* first) -> bool;
    static auto sceneOf(const Node& node) -> uint64_t; // its World3D, as the budget's views name it
    std::vector<FieldShapes*> shapes_; // of the Field Sources in the tree
    std::vector<FieldPhysicsEvent> physics_;
    void applyPhysicsEvents(const StageItem* items, std::size_t count);
    // #175: hands the newest scene depth to the effect world while one of the frames' effects collides with it.
    CpuSceneDepthImage sceneDepth_;
    bool sceneDepthSet_ = false, sceneDepthTest_ = false;
    void updateSceneDepth(const StageItem* items, std::size_t count, godot::Viewport* viewport);
    // #203 stage C: shared names effects read that nothing publishes, by the advance they were first seen.
    int64_t advances_ = 0;
    std::map<std::string, int64_t> danglingSince_;
    std::vector<std::string> danglingWarned_;
    void reportDanglingReads();
protected:
    static void _bind_methods() {}
public:
    ~LiberaSharedEffectWorld() override;
    // The tree's shared world (created on first use).
    static LiberaSharedEffectWorld* of(Node& node);
    // The same without creating it: null when there is none.
    static LiberaSharedEffectWorld* existing(Node& node);
    // An effect whose node left the tree: it is asked at the end of this frame whether it is back.
    void left_tree(LiberaFxEffect& player);
    void _exit_tree() override;
    // The tags, names and attributes here are shared names (sharedName, #593).
    bool set_external_shape(uint64_t id, SharedNames tags, const ExternalFieldShape& shape);
    void remove_external_shape(uint64_t id);
    void takeShapes(FieldShapes& source);
    void forgetShapes(FieldShapes& source);
    bool query_fields(SharedNames tags, int mode, int combine, const godot::Vector3& position, FieldQueryResult& out) const;
    const std::vector<FieldPhysicsEvent>& last_physics_events() const { return physics_; }
    // Tests (#175): from the next advance on, this image instead of the readback (width 0 ends it).
    void set_scene_depth_for_test(const CpuSceneDepthImage& image);
    // #201 Shared Point Sets (shared-point-sets.md §8): Godot positions and the world's basis; values: count x
    // attribute count x 4 floats. An empty point list leaves the name.
    bool set_shared_points(uint64_t publisher, NameId name, const std::vector<double>& positions,
                           const std::vector<NameId>& attributes, const std::vector<float>& values);
    void remove_shared_point_publisher(uint64_t publisher);
    bool shared_point_stats(const std::string& name, shared_points::NameStats& out) const;
    // #203 stage C: names effects read at the last advance that nothing publishes.
    std::vector<std::string> dangling_shared_reads() const;
    host::PreparedPlaybackCache prepared;
    LiberaSharedEffectWorld()
    {
        set_process_priority(2147483647);
        set_process_mode(Node::PROCESS_MODE_ALWAYS);
        EffectWorld::create(worldOptions(), world_);
    }
    // #251: the effect world on Godot's WorkerThreadPool (LiberaFxGodotThreads.h).
    static EffectWorldOptions worldOptions();
    // From an effect's own process: it advances in this frame. Another result than Ok: it has failed.
    Result add(LiberaFxEffect& effect, double delta);
    // #179: steps these effects now, together, in one frame of this world (_advance, the editor preview's copies), so they
    // write and read World Fields together as effects of the game do. Those that _process has added are left for it.
    int advance_now(const std::vector<LiberaFxEffect*>& effects, double delta);
    // #187: a preview that starts over is not blown about by its last run. Everything else in the world stays.
    void clear_lingering_wind() { if (world_) world_->clearLingeringWind(); }
    // #290: the effects of this world read and send to this store from the next advance on.
    bool use_globals(const std::shared_ptr<GlobalGameIo>& globals);
    void _process(double delta) override;
};

// #394: what was read from a package, held by its resource (liberafx_package.gd, `plan`): it goes with the resource, or when the
// resource gets other bytes.
class LiberaFxHeldPlan final : public godot::RefCounted {
    GDCLASS(LiberaFxHeldPlan, godot::RefCounted)

public:
    std::shared_ptr<const void> atLoad; // EffectPlans::readAtLoad: all that is held until the first play
    std::shared_ptr<const liberafx::host::EffectPlan> plan;
    std::shared_ptr<liberafx::host::PreparedPools> pools; // what prewarm prepared
    std::shared_ptr<KeptResources> kept = std::make_shared<KeptResources>();
    std::shared_ptr<const PreparedDraws> draws; // what the last play read of its draws

protected:
    static void _bind_methods() {}
};

// #290 (docs/design/game-api.md): the one object of an effect. It is a Node3D: its transform is the Owner Matrix, and
// hiding it or a parent hides the effect (the simulation goes on).
class LiberaFxEffect final : public godot::Node3D {
    GDCLASS(LiberaFxEffect, godot::Node3D)

    // What draws a play. The play itself, with its host, its time and its state, is player_'s.
    struct Playback final {
        std::unique_ptr<PackageRenderRenderer> renderer;
        std::unique_ptr<PackageGpuRenderer> gpu;
        bool prepared = false; // its host came from a pool
        godot::PackedByteArray package; // shared with the caller, not a copy: which effect it is, for messages (#192)
        std::shared_ptr<const host::AssetOverride> assetOverride; // #141: the transferred package it plays
        std::shared_ptr<const host::EffectPlan> plan; // #394: held, so that other plays of the effect find it
    };

public:
    static String uuidString(const std::uint8_t* bytes);
    static String nameText(const char* utf8);
    static bool parse_node_id(const String& text, std::array<std::uint8_t, 16>& id);
    static godot::Variant propertyVariant(std::array<double, 16> values, std::uint8_t width, bool isColor, bool isWorld,
        const CoordinateBasis& basis);

    // The same six in every engine, in this order. Paused is not a state: a paused effect is Playing or Ending.
    enum State { STATE_IDLE = 0, STATE_LOADING, STATE_PLAYING, STATE_ENDING, STATE_FINISHED, STATE_FAILED };

    // LiberaFxGodotPlayerFinished.cpp (#290, docs/design/game-api.md §10): why a play is over, the same numbers in every
    // engine (liberafx::FinishReason), and what happens to the node then.
    enum FinishReason { REASON_ENDED = 0, REASON_STOPPED, REASON_FAILED };
    enum WhenFinished { WHEN_FINISHED_NOTHING = 0, WHEN_FINISHED_HIDE, WHEN_FINISHED_FREE };
    void set_when_finished(int choice);
    int get_when_finished() const { return whenFinished_; }
    // Of LiberaFxGlobals, in the frame of the effects. The node may be gone after each of them.
    void tellGameIo(const StageEvent& event);
    void tellError(const StageEvent& event);
    void tellFinished(const StageEvent& event);

    // LiberaFxGodotPlayerClip.cpp (#370, docs/design/clips.md): what an AnimationPlayer keys. true plays, false finishes.
    void set_active(bool on);
    bool get_active() const { return active_; }
    // The AnimationPlayer with that key: when it stops, or plays something else, before the key that ends the range.
    void set_clip_player(const NodePath& path);
    NodePath get_clip_player() const { return clipPlayer_; }
    // Why the range ended: the same reasons in every engine. Unknown is said, never guessed.
    enum ClipEnd { CLIP_END_UNKNOWN = 0, CLIP_END_REACHED_END, CLIP_END_BLENDING_OUT, CLIP_END_INTERRUPTED, CLIP_END_JUMPED, CLIP_END_OWNER_GONE };
    // For the game's script. True: it has ended the effect itself; otherwise finish() follows.
    GDVIRTUAL2R(bool, _clip_ending, int, double)

    // LiberaFxGodotPlayerState.cpp. The imported LiberaFxPackage; another one plays from the next play() on.
    void set_package(const Ref<godot::Resource>& package);
    Ref<godot::Resource> get_package() const { return package_; }
    void set_autoplay(bool on) { autoplay_ = on; }
    bool get_autoplay() const { return autoplay_; }
    // The DirectionalLight3D on this effect's lit fluids; empty: the brightest one of the scene.
    void set_scene_light(const godot::NodePath& path) { sceneLight_ = path; }
    godot::NodePath get_scene_light() const { return sceneLight_; }
    // Engine resources by the package's identity, applied at play(). They win over the package's own; a set_*_binding
    // call wins over both.
    void set_mesh_bindings(const Dictionary& bindings) { bindingMaps_[0] = bindings; }
    Dictionary get_mesh_bindings() const { return bindingMaps_[0]; }
    void set_texture_bindings(const Dictionary& bindings) { bindingMaps_[1] = bindings; }
    Dictionary get_texture_bindings() const { return bindingMaps_[1]; }
    void set_material_bindings(const Dictionary& bindings) { bindingMaps_[2] = bindings; }
    Dictionary get_material_bindings() const { return bindingMaps_[2]; }
    // From 0; goes on when paused; nothing when playing. Loading while a soft library of the package is not bound yet.
    int play();
    int restart();
    // At once, everything goes; with a Signal an effect that listens to it gets it and ends by itself (#289).
    int stop(const String& signal = String()) { return stopWith(signal); }
    int stop_id(std::int64_t signalId) { return stopWith(GameName::of(signalId)); }
    // The soft end: emission stops, Owner Destroy reaches the live instances, and once everything has ended On Destroy
    // fires and the effect is finished. seconds (effect time): the latest end from now, 0 = now; negative = no limit.
    int finish(double seconds = -1.0);
    void set_paused(bool on);
    bool get_paused() const { return Thread::is_main_thread() && player_ && player_->paused(); }
    State get_state() const;
    // #153: capacity = hosts prepared now; the pool grows in chunks of that size up to the profile's preparedHostPool.
    int prewarm(int capacity = 16, int workers = 4);

    int set_time_scale(double ratio);
    double get_time_scale() const { return timeScale_; }
    // #250: a fixed-step effect draws between its last two steps (one step behind, no stutter); off draws the last step.
    // The simulation is the same either way. The default is kLbRenderInterpolationDefault.
    int set_render_interpolation(bool on);
    bool get_render_interpolation() const { return renderInterpolation_; }
    // #250: the fraction between the last two steps this frame draws: 0 to < 1 while it interpolates, else 1.
    double get_render_blend() const;
    // #416 (docs/design/game-seed.md): with override_seed this placed effect plays with its seed, whatever Use Seed in the effect
    // says, and takes none from LiberaFxRandom; set_seed turns it on. Set it before play: born particles keep theirs.
    void set_override_seed(bool on);
    bool get_override_seed() const { return overrideSeed_; }
    void clear_seed() { set_override_seed(false); }
    // The seed of the play, also of a Shared or Truly Random one.
    int set_seed(std::int64_t seed);
    std::int64_t get_seed() const { return seed_; }
    std::int64_t get_instance_seed() const;
    double get_effect_time() const; // seconds; the last one once finished
    std::int64_t get_effect_id() const; // #352: of what plays now; 0: nothing. This and the next: LiberaFxGodotStateSignals.cpp
    int set_coordinate_basis(int axisX, int axisY, int axisZ, double unitsPerMetre);
    PackedFloat64Array convert_coordinates(const PackedFloat64Array& values, int kind, bool toHost) const;
    int set_property_spatial(const String& name, int kind, const PackedFloat64Array& values) { return setPropertySpatial(name, kind, values); }
    int set_property_spatial_id(std::int64_t id, int kind, const PackedFloat64Array& values) { return setPropertySpatial(GameName::of(id), kind, values); }
    // Previews and tests (_play_package, _advance, _advance_together): package bytes without a LiberaFxPackage. Replaces
    // what plays; bytes that cannot play leave it playing.
    int play_package(const PackedByteArray& packageBytes);
    // Every engine asset the package names, in every scope and renderer (LiberaFxGodotPackageDependencies.cpp); for liberafx_resource_adapter.gd.
    static godot::PackedStringArray _package_resources(const PackedByteArray& packageBytes);
    static Ref<godot::RefCounted> _read_at_load(const PackedByteArray& packageBytes); // #589: for the package resource
    static String _package_problem(const PackedByteArray& packageBytes); // #647: empty when the project may import it

    int advance(double delta);
    int advance_for_picture(double delta); // #400: a step of a sequence of pictures that is not shown in real time
    // #179: advances this player and `others` (LiberaFxEffects of the same tree) by delta in one frame of the
    // tree's shared world, so they meet in World Fields like game players; one that does not play is left out.
    int advance_together(const godot::Array& others, double delta);
    static LiberaFxEffect* of(std::uint64_t instanceId); // null: it is gone
    // The camera of the Game view, and of what is made once for every camera: camera_path, else the viewport's current Camera3D.
    Camera3D* gameCamera() const;
    // #187: the previews call it when they start over (LiberaSharedEffectWorld::clear_lingering_wind).
    int clear_lingering_wind();

    LiberaSharedEffectWorld* shared_world();
    // #100: the native effect instance a LiberaFieldSource names in ignored_effects (null when not playing).
    const SpawnableHost* field_host() const { return playing(); }
    // A Spawnable instance began or ended (Stage::scopes).
    void scopeChanged(const StageScopeChange& change);
    // After the advance: the picture of this frame. No handler runs in it. Not Ok: the play has failed.
    int drawFrame();
    // Core has ended the play in the advance: with an error of this host, or by a Force of the whole effect.
    int endedInAdvance(const SpawnableHost& host, Result result);

    // Playing or Ending, paused or not.
    bool is_playing() const { return Thread::is_main_thread() && playing(); }

    // #141: true while this playback plays a package the editor transferred for its asset (debug builds).
    bool is_playing_asset_override() const
    {
        return Thread::is_main_thread() && playback_ && playback_->assetOverride != nullptr;
    }

    // #141 (LiberaFxGodotAssetOverride.cpp): the resource bindings the renderers resolve identities through.
    bool hasResourceBinding(host::EngineAssetKind kind, const std::string& identity) const;
    void bindResource(host::EngineAssetKind kind, const std::string& identity, const Ref<godot::Resource>& resource);


private:
    // Every call of the game belongs on the main thread. True: it does not come from there; one warning per call name.
    bool wrongThread(const char* call) const { return offMainThread(call, toldCalls_); }
    mutable std::set<std::string> toldCalls_;

public:
    static bool offMainThread(const char* call, std::set<std::string>& told);
    std::int64_t get_playback_generation() const
    {
        return Thread::is_main_thread() ? static_cast<std::int64_t>(playbackGeneration_) : -1;
    }

    String get_gpu_error() const { return Thread::is_main_thread() ? gpuError_ : String{}; }

#ifdef LIBERAFX_GODOT_TEST_HOOKS

    Dictionary _test_read_gpu_particles(std::int64_t emitter);

    // GPU topology `topology` of emitter: counters (8), points (PackedFloat32Array, 12 per point,
    // at most 64 points), published (the image's counter texels) and topologies (the emitter's count).
    Dictionary _test_read_gpu_topology(std::int64_t emitter, std::int64_t topology);

    // GPU metaball surface of emitter: draw_vertices, published, max_vertices, bounds, vertices.
    Dictionary _test_read_gpu_metaball(std::int64_t emitter);

    // GPU Point Set sources of emitter (#140): publishes (Array of Dictionary: set, topology, points, primitives,
    // region_words, region and reference (PackedByteArray), read_back, queued, handed_over).
    Dictionary _test_read_gpu_point_sets(std::int64_t emitter);
    // #175 GPU decals of emitter: active, queued, received, positions and sizes (PackedVector3Array, global).
    Dictionary _test_read_gpu_decals(std::int64_t emitter);
    Dictionary _test_gpu_particle_sort(const godot::PackedByteArray& particles, const godot::PackedFloat32Array& outputs,
        const godot::PackedFloat32Array& camera, const godot::PackedInt64Array& info);

    // #175 CPU scene depth: the shared world uses this image (width x height, row 0 at the top, Godot units along the
    // view) instead of the readback; camera: 16 doubles, row-major, columns Right, Up, Forward (view), Position.
    // width 0 ends it. Returns whether the image is in use.
    bool _test_set_cpu_scene_depth(const godot::PackedFloat32Array& depth, std::int64_t width, std::int64_t height,
        const godot::PackedFloat64Array& camera, double p00, double p11);
    // Root CPU particles of one system: 10 doubles each (id, x, y, z, r, g, b, a, size x, size y).
    PackedFloat64Array _test_read_cpu_particles(const String& systemId);
    // #257: the span times (SpanTimes, ms summed over the frames since the last call) as process, world, complete,
    // render and frames; reading resets them.
    Dictionary _test_span_times();
    static std::int64_t _test_package_readings(); // of this process so far
    void _test_clear_prepared_pools(); // a test starts from nothing; effects that play keep their hosts
    godot::PackedStringArray _test_configuration_warnings() const { return _get_configuration_warnings(); }
    // #192: the vertices of each Procedural Model that plays, as they are drawn (PackedVector3Array, the mesh's space).
    godot::Array _test_read_model_vertices();
    // #394: the memory of the live instances' procedural resources, against their limit.
    std::int64_t _test_graphics_memory();
    // #290: moves the host's clock ahead, so every later advance fails (time may not go back).
    int _test_break_clock();
    void _test_preview_clip() { startClipPreview(); } // as in the editor
    // #268: compute shaders compiled and reused through the SPIR-V cache since the process started (compiles, hits).
    Dictionary _test_shader_cache();
    Dictionary _test_prepared_draws();
    // #274: GPU particle simulation since the last call (any player): compute lists, dispatches and uploads; reading resets.
    Dictionary _test_gpu_dispatch_counts();
    // #274: the systems of one template step in one pool (true, the default) or each on its own (any player).
    void _test_set_gpu_batching(bool enabled);
    void _test_set_gpu_live_only(bool enabled); // #309: simulation dispatches over every slot when false (any player)
    void _test_set_gpu_live_draw(bool enabled); // #295: draws attached from here on
    // #278 prototype B (measurement only): pools across players, one world scope a frame around the players' advance.
    void _test_begin_gpu_world_batch();
    void _test_trim_gpu_pools();
    std::int64_t _test_end_gpu_world_batch();
    void _test_release_gpu_world_batch();
    // Pool memory: this player's pools (A) or, with world = true, the world pools (B).
    Dictionary _test_gpu_batch_memory();
    // #151 fix 2b: the first root CPU sprite drawn on the CPU path and on the GPU sprite chain from the same particles:
    // result, eligible, instances, worst (relative difference), failures and first_failure.
    Dictionary _test_cpu_sprite_parity();
    // #265 draw batching: on or off for every shared world (the project setting libera_fx/render/batch_draws until
    // set), and the batches this player's shared world drew at its last flush (batches, members).
    void _test_set_draw_batching(bool enabled);
    void _test_set_time_per_particle(bool enabled); // #300: false puts a sprite's material time back into its material
    void _test_set_cpu_sprites_on_gpu(bool enabled); // #300: the CPU instance path on a renderer with a RenderingDevice
    Dictionary _test_draw_batching();
    Dictionary _test_cpu_model_parity(); // #285 stage 2

    // Scene Depth (W7c): inject a linear depth image seen by a view (12 doubles: three
    // world → view rows, x right, y up, z forward) with projection P00 / P11.
    bool _test_set_scene_depth(const godot::PackedFloat32Array& depth, int64_t width, int64_t height,
                               const PackedFloat64Array& rows, double p00, double p11);
    // The captured depth: width, height, p00, p11, rows (12) and the depth at the center texel.
    Dictionary _test_scene_depth_info();

    Dictionary _test_read_fluid_fields();
    Dictionary _test_read_fluid_3d();
    Array _test_fluid_fields();
    Array _test_fluid_times();
    Array _test_particle_fields();
    void _test_lose_fluid_readbacks(int count); // the next read-backs of fluids come back empty
#endif

    PackedFloat64Array read_value(const String& nodeId);

    Array get_game_io_ports() const;
    // #424: what this node gives an Input Property to start with, in place of the package's Initial value.
    int set_initial_property(const String& name, const godot::Variant& value);
    int clear_initial_property(const String& name);

    // #290: value is a bool, a number, a Vector2/3/4, a Color, a Transform3D or an array of numbers. What the port
    // declares decides: a Vector3 for a World Position is a Godot position and a Transform3D for a Matrix a Godot
    // transform, converted once; everything else, and every array of numbers, is in effect space.
    // #593: the number of a name for the methods that end in _id. A game gets it once; the calls by name make it each time.
    static std::int64_t name_id(const String& name) { return static_cast<std::int64_t>(GameName(name).id.value); }
    int set_property(const String& name, const godot::Variant& value) { return setProperty(name, value); }
    int set_property_id(std::int64_t id, const godot::Variant& value) { return setProperty(GameName::of(id), value); }
    // An Input Property's value that holds now, or an Output Property's of the last step (null when there is none).
    godot::Variant get_property(const String& name) const { return getProperty(name); }
    godot::Variant get_property_id(std::int64_t id) const { return getProperty(GameName::of(id)); }
    int clear_property(const String& name) { return clearProperty(name); }
    int clear_property_id(std::int64_t id) { return clearProperty(GameName::of(id)); }
    int clear_properties();
    // A Signal, with its value when it carries one (#196, docs/design/signal-values.md).
    int send_signal(const String& name, const godot::Variant& value = godot::Variant()) { return sendSignal(name, value); }
    int send_signal_id(std::int64_t id, const godot::Variant& value = godot::Variant()) { return sendSignal(GameName::of(id), value); }
    // values in Godot coordinates of the given kind (0 position .. 5 transform).
    int send_signal_spatial(const String& name, int kind, const PackedFloat64Array& values) { return sendSignalSpatial(name, kind, values); }
    int send_signal_spatial_id(std::int64_t id, int kind, const PackedFloat64Array& values) { return sendSignalSpatial(GameName::of(id), kind, values); }

    int force_terminate_child(const String& containerId, std::int64_t instanceId);

    int set_instance_property(const String& containerId, std::int64_t instanceId, const String& name, const PackedFloat64Array& values)
    {
        return setInstanceProperty(containerId, instanceId, name, values);
    }
    int set_instance_property_id(const String& containerId, std::int64_t instanceId, std::int64_t id, const PackedFloat64Array& values)
    {
        return setInstanceProperty(containerId, instanceId, GameName::of(id), values);
    }

    // The generation of a live child instance (it changes with every play), 0 when it does not live.
    std::int64_t get_instance_target(const String& containerId, std::int64_t instanceId) const;
    // In effect space, as set_instance_property takes them; empty when there is none.
    PackedFloat64Array get_instance_property(const String& containerId, std::int64_t instanceId, const String& name) const
    {
        return getInstanceProperty(containerId, instanceId, name);
    }
    PackedFloat64Array get_instance_property_id(const String& containerId, std::int64_t instanceId, std::int64_t id) const
    {
        return getInstanceProperty(containerId, instanceId, GameName::of(id));
    }

    int fire_instance_signal(const String& containerId, std::int64_t instanceId, const String& name)
    {
        return fireInstanceSignal(containerId, instanceId, name);
    }
    int fire_instance_signal_id(const String& containerId, std::int64_t instanceId, std::int64_t id)
    {
        return fireInstanceSignal(containerId, instanceId, GameName::of(id));
    }
    // #196: kind -1 keeps the values as they are; 0-5 converts Godot coordinates (position .. transform).
    int fire_instance_signal_value(const String& containerId, std::int64_t instanceId, const String& name,
        const PackedFloat64Array& values, int kind)
    {
        return fireInstanceSignalValue(containerId, instanceId, name, values, kind);
    }
    int fire_instance_signal_value_id(const String& containerId, std::int64_t instanceId, std::int64_t id,
        const PackedFloat64Array& values, int kind)
    {
        return fireInstanceSignalValue(containerId, instanceId, GameName::of(id), values, kind);
    }

    bool bind_script_action(const String& signalName, const godot::Callable& handler, const String& resultProperty);

    bool unbind_script_action(const String& signalName)
    {
        return !wrongThread("unbind_script_action") && scriptActions_.erase(signalName);
    }

    // LiberaFxGodotPlayerSignals.cpp. #290: a handler for each Output Signal of this name; it stays over stop and restart.
    int bind_signal(const String& name, const godot::Callable& handler);
    int unbind_signal(const String& name, const godot::Callable& handler);
    // For LiberaFxGameIoEvent.get_property; null when that event is not with its handlers now.
    godot::Variant eventProperty(std::uint64_t delivery, std::uint32_t properties, const String& name) const;

    int dispatch_signal(const String& nodeId);

    int set_node_parameter(const String& containerId, const String& nodeId,
        int inputSlot, int component, bool isInt32, int intValue, double floatValue);

    int apply_parameter_delta(const PackedByteArray& jsonUtf8);

    int set_owner_matrix(const PackedFloat64Array& values);

    // #144 stage 5 (large worlds): the instance origin O in Godot coordinates, [x, y, z, fixed] (fixed 1 once the first
    // Owner Matrix or the start fixed it). Particle and draw values the effect outputs are relative to it. Empty
    // without a playing package.
    PackedFloat64Array get_effect_origin() const;
    // The origin for the next play instead of the owner's position (world position, Godot units). Call it before
    // play; it applies to effects that read Owner Matrix (others keep O at the world origin) and stays until
    // clear_effect_origin.
    void set_effect_origin(const godot::Vector3& world_position);
    void clear_effect_origin();

    // #144 cross-platform determinism (docs/design/vm-typed-values.md, "Determinism rules"): Core's deterministic math
    // and VM table operations hashed over fixed inputs against the golden bits, in this GDExtension build. Keys:
    // matches, contraction_off (bools), functions, operations, expected_functions, expected_operations (hex strings).
    static Dictionary math_determinism_check();
    // #217: the unresolved hard dependencies of a package's dependency table (nothing is loaded).
    static godot::PackedStringArray check_package_dependencies(const godot::PackedByteArray& bytes);
    // For the importers: what of the effect the Compatibility renderer cannot play: {particles, fluids: bool, textures:
    // PackedStringArray, the names of the Procedural Textures that no file shows}. textures: the import's texture_assets.
    static godot::String renderer_id(); // #391: for the hello of the live preview
    static godot::Dictionary parts_for_rendering_device(const godot::PackedByteArray& bytes, const godot::Dictionary& textures);

    int set_preview_transform(const PackedFloat64Array& values);
    godot::Transform3D get_preview_transform() const { return previewTransform_; }
    // #179 preview motion copies take the previewed player's mesh, texture and material bindings.
    int copy_bindings_from(godot::Node* source);

    int set_mesh_binding(const String& identity, const Ref<Mesh>& mesh);

    int clear_mesh_binding(const String& identity);

    int set_texture_binding(const String& identity, const Ref<Texture2D>& texture);

    int clear_texture_binding(const String& identity);

    int set_material_binding(const String& identity, const Ref<godot::Material>& material);

    int clear_material_binding(const String& identity);

    void set_camera_path(const NodePath& path)
    {
        if (Thread::is_main_thread()) {
            cameraPath_ = path;
        }
    }

    NodePath get_camera_path() const { return cameraPath_; }
    // #109: Godot has no engine-wide effects quality, so the game sets the tier (0 Low … 4 Cinematic; -1 = not provided).
    void set_quality_tier_override(int64_t tier) { qualityTier_ = tier < -1 ? -1 : tier > 4 ? 4 : static_cast<int>(tier); }
    int64_t get_quality_tier_override() const { return qualityTier_; }
    // #146: this player's own tier, else the game's (LiberaFxQuality), else the profile default; -1 = not provided.
    int effectiveQualityTier() const noexcept;
    // #88: where CPU particle topologies are built (-1 = the project's libera_fx/runtime/topology_backend, 0 Parent,
    // 1 ComputeOnly); applies to the next play.
    void set_topology_backend(int64_t backend) { topologyBackend_ = backend < -1 ? -1 : backend > 1 ? 1 : static_cast<int>(backend); }
    int64_t get_topology_backend() const { return topologyBackend_; }
    // #88: the playing effect's particle-topology Ribbon renderers: backend, compute_updates, cpu_updates, fallback,
    // fallback_name and vertices (their generated vertices as floats; diagnostics and tests).
    godot::Dictionary get_topology_ribbons() const;
    // #135: skip render data of draws outside the camera's view (false = always build, debugging).
    void set_skip_unseen_draws(bool skip) { skipUnseenDraws_ = skip; }
    bool get_skip_unseen_draws() const { return skipUnseenDraws_; }
    // #413 (docs/design/bounds.md, "What the preview measures"): for the editor's preview, not for games: true forgets what was
    // seen and measures from the next advance on where the GPU sprites, models and ribbons are drawn; false stops.
    void set_measure_draw_boxes(bool measure);
    // One Dictionary per renderer that drew: node (the GPU Particle), renderer (its flow id, or the Ribbon Renderer's node id), camera
    // (its Bounds are a Camera box), min and max (three numbers each: metres in the space of its Bounds), near_min and near_max
    // (the same around the place of the camera at each time).
    godot::Array get_draw_boxes() const;
    // #135: one entry per renderer card: kind, node_id, state ("drawn", "unseen", "skipped (not visible)"), built, skipped.
    godot::Array get_draw_visibility() const;
    // #109 platform profile (.lfxprofile path, e.g. res://LiberaFx.lfxprofile), for every effect of the game (Core's GameProfile);
    // limits apply to the next play.
    void set_runtime_profile(const String& path);
    String get_runtime_profile() const { return runtimeProfilePath_; }
    // #376: the safety limits of a Spawnable Group: its most live instances (the runtime's own limit is the highest) and the bytes they may use, as Max
    // Active Per Template and Memory Budget Bytes Per Template in Unreal and Unity. 0 = the runtime's own limit; a platform
    // profile that sets them goes first. For the next play.
    void set_max_active_per_template(int64_t count) { maxActivePerTemplate_ = std::clamp<int64_t>(count, 0, static_cast<int64_t>(liberafx::kLbMaxInstancesPerGroup)); }
    int64_t get_max_active_per_template() const { return maxActivePerTemplate_; }
    void set_memory_budget_bytes_per_template(int64_t bytes) { memoryBudgetBytesPerTemplate_ = bytes <= 0 ? 0 : std::max<int64_t>(bytes, 1024); }
    int64_t get_memory_budget_bytes_per_template() const { return memoryBudgetBytesPerTemplate_; }
    // #233 (LiberaFxGodotPlayerBudget.cpp): hidden by the budget or the game, applied to the player's own render roots
    // (simulates, draws nothing).
    void apply_budget_visibility(bool hidden);
    // #125 (LiberaFxGodotViewPlace.h): a View Place's effect. Its scopes of the view Game draw in the place's view from the
    // next play on, and an Input Property PlaceSize (Vector2, metres) follows the place's size, from the first step on.
    void join_place(const String& view, const godot::Vector2& sizeInMetres) { placeView_ = view; placeSize_ = sizeInMetres; }
    void set_place_size(const godot::Vector2& metres);
    // #289 (LiberaFxGodotPlayerGameTags.cpp, docs/design/instance-tags-and-time.md): the effect's game tags (the
    // team's game rules) added when it starts playing, and the time source: the node's process_mode decides whether it
    // runs while the tree is paused (Godot's own rule); ignore_time_scale advances it by real time instead of the
    // process delta (which Engine.time_scale scales).
    void set_game_tags(const godot::PackedStringArray& tags) { gameTags_ = tags; }
    godot::PackedStringArray get_game_tags() const { return gameTags_; }
    void set_ignore_time_scale(bool on) { ignoreTimeScale_ = on; }
    bool get_ignore_time_scale() const { return ignoreTimeScale_; }
    SpawnableHost* game_tag_host() const { return playing(); }
    // After a call that may end the effect inside it. A paused one does not tick, and its frame tells the end.
    int tickToItsEnd(Result result);
    // #94 named camera views: "Game" is camera_path (or the viewport camera), every other name comes from
    // set_camera_view. A view moving farther than camera_cut_distance metres in a frame reports Cut.
    void set_camera_cut_distance(double metres) { cameraCutDistance_ = metres >= 0 && std::isfinite(metres) ? metres : 10; }
    double get_camera_cut_distance() const { return cameraCutDistance_; }
    void set_camera_view(const String& view, const NodePath& camera);
    // #580: the view that takes the place of Game in the next play; only cameras that draw it show the effect.
    void set_render_view(const String& view) { renderView_ = view; }
    String get_render_view() const { return renderView_; }
    // #128 Owner Discontinuity (LiberaFxGodotPlayerDiscontinuity.cpp): a reported jump of the owner (or camera) is
    // published once, before the next advance, through the reserved __LFX_DISCONTINUITY* inputs. Several reports in
    // one frame keep the first previous and the latest next and kind. Game kinds are >= 0 (negatives become 0).
    void report_owner_discontinuity(const godot::Transform3D& previous, const godot::Transform3D& next, int64_t kind);
    // previous = the owner transform last published, next = the owner's current global transform.
    void report_owner_jump(int64_t kind = 0);
    // Auto-detection, each skipped on the first frame: re-parenting (kind -1), a move farther than
    // teleport_distance metres in one frame (kind -2, 0 = off) and a Game camera cut (kind -3, camera matrices).
    void set_detect_reattach(bool value) { detectReattach_ = value; }
    bool get_detect_reattach() const { return detectReattach_; }
    void set_teleport_distance(double metres) { teleportDistance_ = metres > 0 && std::isfinite(metres) ? metres : 0; }
    double get_teleport_distance() const { return teleportDistance_; }
    void set_detect_camera_cut(bool value) { detectCameraCut_ = value; }
    bool get_detect_camera_cut() const { return detectCameraCut_; }

    godot::Dictionary get_render_stats() const;
    // #128 limits and costs: CPU time, particles, bytes, GPU capacity and bytes, vertices, instances, per system and
    // every counter with the limit that caused it (docs/site/limits-and-costs.md).
    godot::Dictionary get_statistics() const;
    // #445, #352 for the editor's preview (docs/design/preview-report.md): the JSON of SpawnableHost::previewReport; after an
    // error, that of the moment it came. "" when nothing plays.
    godot::String get_preview_report() const;
    // #153: the shared world's prepared pools (hosts, active, idle, growths, exhausted, reserved/budget bytes).
    godot::Dictionary get_prepared_pool_statistics();
    // #153: frees idle prepared hosts of the shared world's pools down to `keep` each (0 = each pool's starting
    // capacity). Playing effects stay; the pools grow again when needed. For a loading screen or a scene change.
    bool trim_prepared_pools(int64_t keep = 0);

    // #508: the node's own work comes by notifications (_notification), never by _ready, _process and the like: a script on the
    // node that has a function of that name takes its place. Each frame is Godot's internal processing, which the script's
    // set_process does not switch.
    void ready();
    void process(double delta);
    // The effect survives when the node is in the tree again within the same frame (reparent, or remove_child and
    // add_child); otherwise it stops at the end of that frame (LiberaFxGodotPlayerState.cpp).
    void entersTree();
    void leavesTree();

public:
    godot::PackedStringArray _get_configuration_warnings() const override; // #526: values for the screen, and no Controller

protected:
    static void _bind_methods();
    void _validate_property(godot::PropertyInfo& property) const;
    // LiberaFxGodotPlayerInitial.cpp. #424: "properties/<name>", what this node gives the effect's Input Properties to start with.
    void _get_property_list(godot::List<godot::PropertyInfo>* list) const;
    bool _get(const godot::StringName& property, godot::Variant& value) const;
    bool _set(const godot::StringName& property, const godot::Variant& value);
    bool _property_can_revert(const godot::StringName& property) const;
    bool _property_get_revert(const godot::StringName& property, godot::Variant& value) const;
    void _notification(int what);

private:
    static int code(Result result) { return static_cast<int>(result); }

    static String ioKindName(std::uint8_t kind);

    Result updateCurrentCamera(SpawnableHost& host) const;
    void findBoneAttachments();
    void followBones() const;
    std::vector<godot::ObjectID> boneAttachments_; // above this node, the outermost first
    // #103: gives the host every Engine Mesh its Point Sets need, from the mesh bindings.
    Result supplyPointSetMeshes(SpawnableHost& host) const;
    Result supplyPointSetAssets(SpawnableHost& host) const;
    Result supplyPointSetMesh(SpawnableHost& host, const std::string& identity, const godot::Ref<godot::Mesh>& mesh, bool skinned) const;
    Result supplyPointSetTextures(SpawnableHost& host) const;
    // #103 phase 5: each Skeletal Mesh Point Set's pose, before every advance (from updateCurrentCamera).
    Result publishPointSetPoses(SpawnableHost& host) const;
    struct PointSetSkin { NameId identity; godot::ObjectID instance; std::uint32_t boneCount = 0, morphCount = 0; };
    mutable std::vector<PointSetSkin> pointSetSkins_;
    // #105 Engine Splines (Path3D per slot; default: Path3D siblings and parent) and External Points, sent before
    // every advance when they change (LiberaFxGodotPlayerPointSetCurves.cpp).
    Result publishPointSetCurves(SpawnableHost& host) const;
    std::map<NameId, std::vector<godot::ObjectID>> splineBindings_; // slots are shared names (#593)
    // The text is the one that set_point_set_points got: a script may give the points in every frame.
    struct PointSetPointsSlot { String text; NameId slot; std::vector<float> vertices; bool dirty = true; };
    mutable std::vector<PointSetPointsSlot> pointSetPoints_;
    mutable std::map<NameId, std::vector<std::vector<float>>> sentSplineKnots_; // by slot, one entry a spline; empty: nothing sent
    // #165 bones and sockets in External Points slots (LiberaFxGodotPlayerBoneSlots.cpp), before every advance.
    Result publishBoneSlots(SpawnableHost& host) const;
    struct BoneSlotState {
        std::string bones, skeletonPath;
        godot::ObjectID skeleton, parent;
        int boneCount = 0, lookAgain = 0;
        struct Point { int bone = -1; godot::ObjectID node; }; // both empty: missing
        std::vector<Point> points;
        // Filled only when the effect reads how far the bones have turned: the bone of each point, and its rest pose in the
        // skeleton. A node without a bone above it (-1) has its place in the skeleton as it was found.
        struct Rest { int bone = -1; godot::Transform3D pose; };
        std::vector<Rest> rests;
        std::string saidNoSkeleton;
        bool found = false;
    };
    mutable std::map<NameId, BoneSlotState> boneSlotStates_;
    mutable std::map<std::string, std::string> packageBoneSlots_; // the lists the effect brings, read once a host
    mutable bool packageBoneSlotsRead_ = false;
    Dictionary boneSlots_;
    // #593: the slots of this node and of the effect as they were last read, until boneSlots_ says something else.
    struct BoneSlotEntry { NameId id; std::string slot, bones, skeletonPath; godot::NodePath skeleton; };
    mutable std::vector<BoneSlotEntry> boneSlotEntries_;
    mutable Dictionary boneSlotsRead_;
    mutable bool boneSlotEntriesRead_ = false;
public:
    // Slot name to its list ("hand_l, hand_r"), or to {"bones": list, "skeleton": NodePath}. An empty list: the effect's own.
    void set_bone_slots(const Dictionary& slots) { boneSlots_ = slots; }
    Dictionary get_bone_slots() const { return boneSlots_; }
    void set_bone_slot(const String& slot, const String& bones, const godot::NodePath& skeleton);
    void set_point_set_splines(const String& slot, const godot::Array& paths);
    void set_point_set_points(const String& slot, const godot::PackedVector3Array& positions, const godot::PackedColorArray& colors);
private:
    // LiberaFxGodotPlayerState.cpp
    int startPlayback(const PackedByteArray& packageBytes);
    void warnLeftOut(const godot::PackedByteArray& bytes) const; // once a package: the Compatibility renderer
    int startPackage();
    // The package's bytes with its libraries bound. NotReady: a library is not bound yet, or, without a gpuError_, there is no
    // package; InvalidArgument: it can never play. gpuError_ says why.
    Result packageBytes(PackedByteArray& out);
    void bindPackageResources();
    void waitForLibraries();
    void pollLibraries();
    int prewarmBytes(const PackedByteArray& bytes, int capacity, int workers);
    // Everything that belongs to a play and is not Core's goes: what draws, and its places in the views.
    void dropPlayback();
    // Only the engine finds it wrong: the play fails, with gpuError_ as its message, or what Core says. Returns why.
    int failPlayer(Result why);
    // The object is gone for the game, though the node may live on outside the tree. Nothing more is told but Gone.
    void ownerGone();
    static void bindFinishedMethods();
    bool hiddenByEnd_ = false;
    int whenFinished_ = WHEN_FINISHED_NOTHING;
    std::unique_ptr<liberafx::Player> player_; // the first play makes it
    liberafx::Player& player();
    void publishOwnerHidden() const;
    friend class LiberaSharedEffectWorld;
    void stopUnlessBack(bool last);
    bool outOfTree_ = false, outOfTreeCheck_ = false; // left the tree; stopUnlessBack will be called
    std::uint64_t outOfTreeFrame_ = 0, outOfTreeOf_ = 0; // the process frame it left in, and the tree
    int failPlay(Result result);
    // The host whose values can be read: the playing one, or the finished one until the next play or stop.
    bool instanceTarget(const String& containerId, std::int64_t instanceId, SpawnableDebugTarget& out) const;
    SpawnableHost* valueHost() const { return player_ ? player_->valueHost() : nullptr; }
    // The host of what plays now, or null.
    SpawnableHost* playing() const { return player_ ? player_->host() : nullptr; }
    // The owner's host transform: the node's global transform, moved by the preview offset.
    godot::Transform3D ownerHostTransform() const;
    // What the owner hangs from, for reattach detection (#128): the parent node's instance id.
    std::uint64_t ownerParentIdentity() const;
    void findAttachment();
    std::uint64_t attachedTo_ = 0;
    // #139: camera views, the Owner Matrix and owner discontinuities are decided by Core (liberafx/engine/Host/LbFrameInputs.h)
    // from what updateCurrentCamera samples. One frame per step of the shared world, or per advance().
    mutable host::FrameInputs frameInputs_;
    void resetDiscontinuity();
    // The host quality before every advance, shared or not (Godot has no single built-in tier: quality_tier_override).
    Result publishHostQuality(SpawnableHost& host) const;
    bool detectReattach_ = true;
    double teleportDistance_ = 0;
    bool detectCameraCut_ = true;
    // #526: the post process values seen by the drawing camera, after every advance
    // (LiberaFxGodotPlayerPostProcess.cpp).
    Result publishPostProcess(SpawnableHost& host) const;


    static bool isScriptAction(const String& name)
    {
        return name.length() > 7 && name.begins_with("action.");
    }

    static bool isScriptPortName(const String& name);

    // A handler may free this node. False: it did.
    bool invokeScriptAction(const String& name, const Ref<LiberaFxGameIoEvent>& event, std::uint32_t play);
    bool callSignalBindings(const String& name, const Ref<LiberaFxGameIoEvent>& event);
    void checkSignalBindings() const;
    static bool alive(std::uint64_t id) { return godot::ObjectDB::get_instance(id) != nullptr; }

    struct SignalBinding final {
        String name;
        godot::Callable handler;
        bool is(const String& other, const godot::Callable& callable) const { return name == other && handler == callable; }
    };
    std::vector<SignalBinding> signalBindings_;
    std::unique_ptr<Playback> playback_;
    CoordinateBasis coordinateBasis_ = CoordinateBasis::godot();
    godot::Transform3D previewTransform_{};
    double timeScale_ = 1;
    bool renderInterpolation_ = liberafx::kLbRenderInterpolationDefault; // #250
    std::uint32_t seed_ = 0;
    bool overrideSeed_ = false;
    // Decided by the play() that starts the effect and kept while it loads; empty: the effect's own number.
    void chooseSeed(const PackedByteArray& packageBytes, bool inGame);
    int startBytes(const PackedByteArray& packageBytes);
    void holdPlan(const std::shared_ptr<const liberafx::host::EffectPlan>& plan) const;
    // LiberaFxGodotPlayerDraws.cpp: the renderers of a play, from what its package holds (PreparedDraws) where that is as it was. viewLayers:
    // of the Render Views that it draws into.
    Result prepareDraws(const std::shared_ptr<const liberafx::host::EffectPlan>& plan, SpawnableHost& host, Playback& candidate, std::uint32_t& viewLayers);
    bool hasOwnBindings() const; // a mesh, texture or material that the package did not bring
    // The plan of a package that is to play; own: the bytes it was asked for. #652: the bytes of an imported resource are read without the check of
    // every byte of their libraries, which the import has made; bytes from elsewhere have it. problem: what a refusal has to say, or empty.
    Result readPlan(const PackedByteArray& own, const PlayedPackage& played, std::shared_ptr<const liberafx::host::EffectPlan>& plan, std::string& problem) const;
    std::optional<std::uint32_t> playSeed_;
    std::optional<std::uint32_t> playTrulyRandom_, playShared_; // the numbers of the two sources, when something in the effect asks for them
    std::string failureReport_; // #445: of the error that ended this play
    Ref<godot::Resource> package_;
    bool autoplay_ = true;
    godot::NodePath sceneLight_;

    // #370: the range of an animation that plays the effect.
    struct Clip final {
        std::uint64_t player = 0; // the AnimationPlayer; 0: nothing is known about the end
        String animation;
        double last = 0;          // its position in the last frame
        double played = 0, length = 0; // of the range, in seconds of the animation
        double playedBeforeJump = -1; // when the last thing the player did was a jump
    };
    static void bindClipMethods();
    void beginClip();
    void endClip(ClipEnd reason);
    void watchClipPlayer();
    void unwatchClipPlayer();
    double clipStep() const;
    ClipEnd keyedClipEnd();
    void clipApplied();
    void clipAnimationFinished(const godot::StringName& name);
    void clipAnimationChanged(const String& name);
    void clipPlayerLeaves();
    void endClipWithoutPlayer(std::int64_t serial);
    void clipOwnerLeaves(bool forGood);
    // In the editor: what is shown of the range at which the animation stands. Times in seconds of the animation.
    struct ClipShown final {
        bool begun = false, ended = false;
        String animation;
        std::uint64_t package = 0;
        double from = 0, length = 0, rate = 1, at = 0; // at: since the start of the range
    };
    void startClipPreview();
    void previewClip();
    ClipShown clipShown_;
    bool clipPreview_ = false; // never in a game
    NodePath clipPlayer_;
    Clip clip_;
    std::uint64_t clipSerial_ = 0;
    bool active_ = false, toldClipPlayer_ = false;
    bool clipWaits_ = false; // active was set to true outside the tree: the range begins when the node comes back
    Dictionary bindingMaps_[3]; // by host::EngineAssetKind
    // The bindings the last play() took from the package and the maps: replaced by the next one.
    std::set<std::pair<host::EngineAssetKind, std::string>> packageBindings_;
    Array waitedLibraries_; // Loading: the soft_libraries of the last try
    std::uint64_t waitedPackage_ = 0; // Loading: the package of the last try
    bool packageChanged_ = false;
    Dictionary scriptActions_;
    MeshBindings meshBindings_;
    TextureBindings textureBindings_;
    MaterialBindings materialBindings_;
    String gpuError_;
    mutable uint64_t hostQualitySerial_ = 0;
    int qualityTier_ = -1;
    int topologyBackend_ = -1;
    liberafx::TopologyBackend hostTopologyBackend() const; // the player's choice, else the project setting
    bool skipUnseenDraws_ = true;
    std::shared_ptr<gpu_detail::GpuDrawBoxLog> drawBoxLog_;
    uint16_t reportedDrops_ = 0; // #109/#128: counters (LbStatistics.h) already warned about
    // #128 (LiberaFxGodotPlayerStatistics.cpp): report the engine's costs and counts to the host, warn once per counter.
    void report_statistics(liberafx::SpawnableHost& host); // after the frame
    void collectStatistics(liberafx::SpawnableHost& host) const; // what only Godot knows, into the host: before anybody reads the statistics
    void tellLosses(liberafx::SpawnableHost& host); // the messages that wait and each kind of loss once; also before the host goes
    bool warnGroupLimit(const liberafx::SpawnableHost& host, liberafx::StatisticsCounter counter) const;
    static godot::String groupName(const liberafx::SpawnableHost& host, const liberafx::InstanceLimitReport& report);
    mutable std::uint64_t reportedVisibilitySkips_ = 0, reportedSpawnDrops_ = 0;
    String runtimeProfilePath_;
    std::string runtimeProfileText_;
    void offerRuntimeProfile(); // to the game
    liberafx::HostQualityTier limitTier() const; // whose limits hold
    int64_t maxActivePerTemplate_ = 0, memoryBudgetBytesPerTemplate_ = 0; // #376: 0 = the runtime's own limit
    // The player's limits, then the profile's: the same for a prepared and an ordinary host, or a play finds no prepared one.
    void applyLimits(liberafx::SpawnableHostOptions& options) const;
    bool budgetHidden_ = false;
    String renderView_; // #580: the game's choice, for the next play
    String playView_ = "Game"; // what a scope of Game draws into in this play
    String placeView_; // #125: empty outside a View Place
    godot::Vector2 placeSize_;
    bool drawsViews_ = false; // it plays and draws on the layer of a view besides Game (render_views::setPlaying)
    void applyPlaceSize(SpawnableHost& host) const;
    // #424: this node's values by name, as they were given, and the ports of the package they belong to.
    // LiberaFxGodotPlayerGameValues.cpp
    struct KeptValue final {
        GameName name;
        GameValue value;
        int kind = -1;             // of set_property_spatial
        std::uint64_t toldOf = 0; // the package that cannot take it, once the console says so
    };
    std::vector<KeptValue> gameValues_;
    int keepGameValue(const GameName& name, const GameValue& value, int kind);
    // #593: behind the calls by name and those by number.
    int stopWith(const GameName& signal);
    int setProperty(const GameName& name, const godot::Variant& value);
    int setPropertySpatial(const GameName& name, int kind, const PackedFloat64Array& values);
    godot::Variant getProperty(const GameName& name) const;
    int clearProperty(const GameName& name);
    int sendSignal(const GameName& name, const godot::Variant& value);
    int sendSignalSpatial(const GameName& name, int kind, const PackedFloat64Array& values);
    int setInstanceProperty(const String& containerId, std::int64_t instanceId, const GameName& name, const PackedFloat64Array& values);
    PackedFloat64Array getInstanceProperty(const String& containerId, std::int64_t instanceId, const GameName& name) const;
    int fireInstanceSignal(const String& containerId, std::int64_t instanceId, const GameName& name);
    int fireInstanceSignalValue(const String& containerId, std::int64_t instanceId, const GameName& name,
        const PackedFloat64Array& values, int kind);
    String shownName() const;
    // #647: returns why, and the log says what the call of the game got wrong, each mistake once per play.
    int refused(GameCallKind kind, const GameName& name, const GameValue* value, int space, Result why);
    bool giveScriptResult(const String& name, const godot::Variant& result);
    void applyGameValues(SpawnableHost& host);

    Dictionary initialProperties_;
    void applyInitialProperties(SpawnableHost& host) const;
    const std::vector<PackageGameIoPort>& packagePorts() const;
    mutable std::vector<PackageGameIoPort> packagePorts_;
    mutable PackedByteArray packagePortsOf_; // the bytes they were read from
    // #289: game tags given to every playback, the time source, and the last real-time sample.
    godot::PackedStringArray gameTags_;
    bool ignoreTimeScale_ = false;
    uint64_t lastProcessTicks_ = 0, lastProcessFrame_ = 0;
    Result applyGameTags(SpawnableHost& host) const;
    double timeSourceDelta(double processDelta);
    static void registerGameTagPlayer(uint64_t id);
    double cameraCutDistance_ = 10;
    struct CameraView { String name; NodePath camera; };
    std::map<NameId, CameraView> cameraViews_; // by the shared name (#593)
    NodePath cameraPath_;
    std::uint64_t playbackGeneration_ = 0;
    // set_effect_origin (#144 stage 5), applied when a host is created, before any owner is published.
    bool hasEffectOrigin_ = false;
    double effectOrigin_[3]{};
public:
    const CoordinateBasis& coordinate_basis() const { return coordinateBasis_; }
    void record_shared_frame(std::size_t effects, const EffectWorldStats& world)
    {
        sharedFrameEffects_ = static_cast<int64_t>(effects); sharedFrameWorkers_ = static_cast<int64_t>(world.lastExecutingLanes);
        sharedFrameAdvanceMs_ = (world.lastParallelSeconds + world.lastBigSeconds + world.lastOwnerSeconds) * 1000; // #251
    }
private:
    int64_t sharedFrameEffects_ = 0, sharedFrameWorkers_ = 0;
    double sharedFrameAdvanceMs_ = 0;
};

} // namespace liberafx::godot_adapter

VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaFxEffect::State);
VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaFxEffect::FinishReason);
VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaFxEffect::WhenFinished);
VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaFxEffect::ClipEnd);
