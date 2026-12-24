// PackageFluid3DRenderer: the Fluid 3D domains of a package, their scope instances and pushing Fields.
#include "LiberaFxGodotFluid3D.h"
#include "LiberaFxGodotFluid3DBridge.h"
#include "LiberaFxGodotFluid3DVolume.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaFxGodotSceneLight.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "../Gpu/LiberaFxGodotTestReadback.h"
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include <godot_cpp/variant/packed_float32_array.hpp>
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter {
namespace {
using namespace godot;
using fluid3d::Bridge;
using fluid3d::Resources;

constexpr auto maximumActiveVolumes = 8u;
constexpr auto volumeBudget = 512ull * 1024 * 1024;

auto fail(String& target, const String& message, Result result = Result::NotReady) -> Result
{
    target = message;
    return result;
}

auto storageBytes(const liberafx::gpu::Fluid3DSettings& settings) -> std::uint64_t
{
    // Seven one-vector grids and the two-vector Published grid, and the light grid of a lit fluid.
    return liberafx::gpu::fluid3DCellCount(settings) * 16 * (liberafx::gpu::kLbFluid3DFieldCount + 1) + liberafx::gpu::fluid3DLightBytes(settings);
}

// With what the Point Sets of its water keep: the records, the points and their scratch (#399).
auto storageBytes(const Fluid3DProgram& program) -> std::uint64_t
{
    auto bytes = storageBytes(program.settings);
    for (const auto& item : program.surfaceEvents)
        bytes += std::uint64_t{item.publish.slots} * liberafx::gpu::kLbGpuParticleStrideBytes + (std::uint64_t{item.publish.regionWords} + item.publish.scratchWords) * 4;
    return bytes;
}

struct VolumeState final {
    Fluid3DProgram program;
    liberafx::gpu::Fluid3DPlan plan{};
    Resources resources;
    Transform3D domainToWorld;
    // #144 stage 5: the domain without the instance origin O (relative, like the GPU consumers' Draw Matrices).
    Transform3D domainRelative;
    bool started = false;
    std::shared_ptr<fluid3d::VolumeDraw> draw;
    // The light the grid was made with: it is made again after a step or when this changes.
    liberafx::gpu::Fluid3DLightPlan light{};
    // #399: frames that stepped since the start (the random step of the spray), and whether the last records may hold points.
    std::uint32_t steppedFrames = 0;
    bool sprayed = false;
};

// Whether the owner shows the effect. Only visibility comes from the owner: its transform never places a volume.
auto ownerVisible(std::uint64_t owner) -> bool
{
    // As Fluid 2D: without a spatial owner the volume is shown.
    auto* node = Object::cast_to<Node>(ObjectDB::get_instance(owner));
    const auto inTree = node && node->is_inside_tree();
    while (node && !Object::cast_to<Node3D>(node))
    {
        if (Object::cast_to<Viewport>(node)) node = nullptr;
        else node = node->get_parent();
    }
    auto* spatial = Object::cast_to<Node3D>(node);
    if (!spatial || !spatial->is_inside_tree()) return inTree;
    return spatial->is_visible_in_tree();
}

auto rowsToTransform(const std::array<std::array<double, 4>, 4>& m, Transform3D& out) -> bool
{
    for (const auto& row : m)
        for (const auto value : row)
            if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) return false;
    if (std::abs(m[3][0]) > 1e-5 || std::abs(m[3][1]) > 1e-5 || std::abs(m[3][2]) > 1e-5 || std::abs(m[3][3] - 1) > 1e-5) return false;
    out = Transform3D(Basis(Vector3(m[0][0], m[1][0], m[2][0]), Vector3(m[0][1], m[1][1], m[2][1]), Vector3(m[0][2], m[1][2], m[2][2])),
        Vector3(m[0][3], m[1][3], m[2][3]));
    return true;
}
} // namespace

struct PackageFluid3DRenderer::Impl {
    std::shared_ptr<Bridge> bridge;
    std::vector<Fluid3DTemplate> templates;
    std::vector<std::unique_ptr<VolumeState>> active;
    std::uint64_t owner = 0;
    std::uint64_t reservedBytes = 0;
    bool reportedDrop = false;
    std::uint64_t droppedCount = 0; // #128: every dropped fluid, for the effect statistics

    // A grid set refused by the pool cap (#123): out stays null and the volume does not run.
    auto createState(const Fluid3DProgram& program, std::unique_ptr<VolumeState>& out, String& detail) -> Result
    {
        const auto bytes = storageBytes(program);
        if (bytes > volumeBudget - reservedBytes)
            return fail(detail, "Active Fluid 3D storage exceeds the 512 MiB effect budget", Result::InsufficientWork);
        auto state = std::make_unique<VolumeState>();
        state->program = program;
        if (!liberafx::gpu::makeFluid3DPlan(program.settings, state->plan))
            return fail(detail, "Invalid Fluid 3D settings or pass plan", Result::InvalidArgument);
        auto collect = gpu_detail::GpuFieldSourceConfig{};
        collect.tags = program.fieldTags;
        collect.cell = program.fieldCell;
        const auto result = bridge->allocate(program.settings, state->plan, collect, program.surfaceEvents, state->resources, detail);
        if (result == fluid3d::kLbDroppedByPool)
        {
            if (!reportedDrop)
                UtilityFunctions::push_warning("LIBERA FX: a Fluid 3D volume was dropped: ", detail, ". Raise fluidMemoryMiB or use smaller grids.");
            reportedDrop = true;
            ++droppedCount;
            detail = String{};
            return Result::Ok;
        }
        if (result != Result::Ok) return result;
        state->resources.fluidField = gpu_detail::makeFluidFieldReadback(program.fluidField);
        for (auto& item : state->resources.surfaceEvents)
        {
            item->source.containerId = program.containerId;
            item->source.instanceId = program.instanceId;
        }
        state->draw = std::make_shared<fluid3d::VolumeDraw>();
        state->draw->source.fields = state->resources.volumeFields;
        state->draw->source.heat = state->resources.volumeHeat;
        state->draw->source.light = state->resources.light.grid;
        state->draw->source.width = program.settings.width;
        state->draw->source.height = program.settings.height;
        state->draw->source.depth = program.settings.depth;
        state->draw->settings = program.settings;
        fluid3d::registerVolume(state->draw);
        reservedBytes += bytes;
        out = std::move(state);
        return Result::Ok;
    }

    void releaseState(std::unique_ptr<VolumeState>& state)
    {
        if (!state) return;
        fluid3d::unregisterVolume(state->draw);
        bridge->release(std::move(state->resources));
        reservedBytes -= storageBytes(state->program);
        state.reset();
    }

    // The light on this fluid now; true when the grid must be made again. domainToWorld is invertible.
    auto lightChanged(VolumeState& state, const Transform3D& domainToWorld) -> bool
    {
        if (!liberafx::gpu::fluid3DLit(state.program.settings)) return false;
        auto scene = liberafx::gpu::Fluid3DSceneLight{};
        auto* node = Object::cast_to<Node>(ObjectDB::get_instance(ObjectID(owner)));
        auto* viewport = node && node->is_inside_tree() ? node->get_viewport() : nullptr;
        if (state.program.settings.light.source == 1 && viewport) scene = fluid3d::sceneLight(*node, *viewport);
        const auto towards = domainToWorld.basis.inverse().xform(Vector3(scene.towards[0], scene.towards[1], scene.towards[2]));
        for (auto k = 0; k < 3; ++k) scene.towards[k] = static_cast<float>(towards[k]);
        auto plan = liberafx::gpu::Fluid3DLightPlan{};
        if (!liberafx::gpu::makeFluid3DLight(state.program.settings, scene, plan)) return false;
        const auto changed = plan.grid != state.light.grid;
        state.light = plan;
        return changed;
    }

    // The points that the water throws in this frame; seconds 0 clears what the last frame left.
    auto spray(SpawnableHost& host, VolumeState& state, const std::array<float, 16>& domainToEffect, double seconds, String& detail) -> Result
    {
        if (state.resources.surfaceEvents.empty() || (seconds <= 0 && !state.sprayed)) return Result::Ok;
        const auto& program = state.program;
        const auto seed = program.instanceId == 0 ? host.instanceSeed() : program.instanceSeed;
        for (const auto& item : state.resources.surfaceEvents)
        {
            auto constants = liberafx::gpu::Fluid3DEventConstants{};
            if (!liberafx::gpu::makeFluid3DEvents(program.settings, item->config.events, domainToEffect, seconds, seed, state.steppedFrames, constants))
                return fail(detail, "Godot rejected the spray of a Fluid 3D", Result::InvalidArgument);
            bridge->dispatchEvents(item, program.settings, constants);
        }
        state.sprayed = seconds > 0;
        if (seconds > 0) ++state.steppedFrames;
        return Result::Ok;
    }

    // domain -> world: the Draw Matrix (identity when unconnected) under the effect basis. The owner's transform never applies.
    // #144 stage 5: domainToWorld is placed at the instance origin O (EffectToHost x Translate(O)); effectToWorld (the
    // basis only) and domainRelative (the domain without O) stay relative to O for the World Field mapping.
    auto placement(SpawnableHost& host, const VolumeState& state, Transform3D& domainToWorld, Transform3D& effectToWorld,
        Transform3D& domainRelative, bool& visible, String& detail) -> Result
    {
        visible = ownerVisible(owner);
        const auto origin = effectOriginOf(host);
        auto basis = Transform3D{};
        if (effectToHost(host.coordinateBasis(), Transform3D{}, basis) != Result::Ok)
            return fail(detail, "Invalid effect coordinate basis", Result::InvalidArgument);
        effectToWorld = basis;
        if (!state.program.hasMatrix)
        {
            domainRelative = effectToWorld;
            return effectToHost(host.coordinateBasis(), Transform3D{}, domainToWorld, origin.data());
        }
        auto rows = std::array<std::array<double, 4>, 4>{};
        for (auto row = 0u; row < 4; ++row)
        {
            auto width = std::uint8_t{};
            const auto& program = state.program;
            const auto read = program.instanceId == 0 ? host.rootValue(program.matrixRows[row].data(), rows[row].data(), width)
                : host.childValue(program.containerId.data(), program.instanceId, program.matrixRows[row].data(), rows[row].data(), width);
            if (read != Result::Ok || width != 4) return fail(detail, "Could not read the Fluid 3D Draw Matrix from its scope", Result::InvalidValueType);
        }
        auto matrix = Transform3D{};
        if (!rowsToTransform(rows, matrix)) return fail(detail, "The Fluid 3D Draw Matrix must be finite and affine", Result::InvalidArgument);
        const auto relative = effectToHost(host.coordinateBasis(), matrix, domainRelative);
        return relative != Result::Ok ? relative : effectToHost(host.coordinateBasis(), matrix, domainToWorld, origin.data());
    }

    ~Impl()
    {
        for (auto& state : active) releaseState(state);
        // The bridge is shared (fluid3d::sharedBridge); it is released at extension uninitialize.
    }
};

PackageFluid3DRenderer::PackageFluid3DRenderer(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
PackageFluid3DRenderer::~PackageFluid3DRenderer() = default;

auto PackageFluid3DRenderer::create(std::vector<Fluid3DProgram> rootPrograms, std::vector<Fluid3DTemplate> templates,
    std::unique_ptr<PackageFluid3DRenderer>& out, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || out) return fail(detail, "Godot Fluid 3D must be created on the main thread", Result::InvalidArgument);
    auto total = rootPrograms.size();
    for (const auto& definition : templates) total += definition.programs.size();
    if (total == 0) return Result::Ok;
    const auto valid = [](const Fluid3DProgram& program) { return liberafx::gpu::validFluid3DSettings(program.settings); };
    if (rootPrograms.size() > maximumActiveVolumes || !std::all_of(rootPrograms.begin(), rootPrograms.end(), valid))
        return fail(detail, "A Godot Fluid 3D scope runs at most 8 valid volumes", Result::UnsupportedBinary);
    for (const auto& definition : templates)
        if (definition.programs.size() > maximumActiveVolumes || !std::all_of(definition.programs.begin(), definition.programs.end(), valid))
            return fail(detail, "A Godot Fluid 3D scope runs at most 8 valid volumes", Result::UnsupportedBinary);
    auto impl = std::make_unique<Impl>();
    impl->templates = std::move(templates);
    auto result = fluid3d::sharedBridge(impl->bridge, detail);
    if (result != Result::Ok) return result;
    for (const auto& program : rootPrograms)
    {
        auto state = std::unique_ptr<VolumeState>{};
        result = impl->createState(program, state, detail);
        if (result != Result::Ok) return result;
        if (state) impl->active.push_back(std::move(state));
    }
    out = std::unique_ptr<PackageFluid3DRenderer>(new PackageFluid3DRenderer(std::move(impl)));
    return Result::Ok;
}

auto PackageFluid3DRenderer::attach(Node& owner, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || !owner.is_inside_tree()) return fail(detail, "Godot Fluid 3D requires an active scene owner");
    impl_->owner = owner.get_instance_id();
    fluid3d::ensureVolumeDrawing(owner.get_viewport());
    return Result::Ok;
}

auto PackageFluid3DRenderer::handleEvent(const SpawnableHostEvent& event, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread()) return fail(detail, "Godot Fluid 3D lifecycle events must run on the main thread", Result::InvalidArgument);
    auto containerId = Fluid3DNodeId{};
    std::copy_n(event.containerId, containerId.size(), containerId.data());
    const auto matches = [&](const auto& state) {
        return state->program.instanceId == event.instanceId && state->program.containerId == containerId;
    };
    if (event.kind == SpawnableHostEventKind::Spawn)
    {
        const auto definition = std::find_if(impl_->templates.begin(), impl_->templates.end(),
            [&](const auto& item) { return item.containerId == containerId; });
        if (definition == impl_->templates.end()) return Result::Ok;
        if (impl_->active.size() + definition->programs.size() > maximumActiveVolumes)
            return fail(detail, "Godot Fluid 3D runs at most 8 active volumes", Result::InsufficientWork);
        if (event.instanceId == 0 || !std::isfinite(event.time) || std::any_of(impl_->active.begin(), impl_->active.end(), matches))
            return fail(detail, "Invalid or duplicate Godot Fluid 3D Spawnable instance", Result::InvalidArgument);
        auto added = std::vector<std::unique_ptr<VolumeState>>{};
        for (const auto& source : definition->programs)
        {
            auto program = source;
            program.containerId = containerId;
            program.instanceId = event.instanceId;
            program.instanceSeed = static_cast<std::uint32_t>(event.seed);
            program.startTime = event.time;
            auto state = std::unique_ptr<VolumeState>{};
            const auto result = impl_->createState(program, state, detail);
            if (result != Result::Ok)
            {
                for (auto& created : added) impl_->releaseState(created);
                return result;
            }
            if (state) added.push_back(std::move(state));
        }
        for (auto& state : added) impl_->active.push_back(std::move(state));
        return Result::Ok;
    }
    if (event.kind == SpawnableHostEventKind::Stop || event.kind == SpawnableHostEventKind::Destroy ||
        event.kind == SpawnableHostEventKind::ForceTerminated)
    {
        const auto all = event.kind == SpawnableHostEventKind::ForceTerminated && event.instanceId == 0;
        auto retired = std::remove_if(impl_->active.begin(), impl_->active.end(), [&](auto& state) {
            if (!all && !matches(state)) return false;
            impl_->releaseState(state);
            return true;
        });
        impl_->active.erase(retired, impl_->active.end());
    }
    return Result::Ok;
}

auto PackageFluid3DRenderer::lastStep() const noexcept -> std::uint32_t
{
    auto last = 0u;
    for (const auto& state : impl_->active) last = std::max(last, state->program.settings.stepOrder);
    return last;
}

auto PackageFluid3DRenderer::advance(SpawnableHost& host, double elapsed, double delta, std::uint32_t step, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || !std::isfinite(elapsed) || elapsed < 0 || !std::isfinite(delta) || delta < 0)
        return fail(detail, "Invalid Godot Fluid 3D frame time", Result::InvalidArgument);
    if (impl_->bridge->hasError(detail)) return Result::NotReady;
    for (auto& state : impl_->active)
    {
        if (state->program.settings.stepOrder != step) continue;
        auto domainToWorld = Transform3D{}, effectToWorld = Transform3D{}, domainRelative = Transform3D{};
        auto visible = false;
        auto result = impl_->placement(host, *state, domainToWorld, effectToWorld, domainRelative, visible, detail);
        if (result != Result::Ok) return result;
        if (std::abs(domainToWorld.basis.determinant()) < 1e-12 || std::abs(effectToWorld.basis.determinant()) < 1e-12)
            return fail(detail, "Fluid 3D placement must be invertible", Result::InvalidArgument);
        state->domainToWorld = domainToWorld;
        state->domainRelative = domainRelative;
        const auto relight = impl_->lightChanged(*state, domainToWorld);
        state->draw->update(domainToWorld, visible, state->light.draw);
        const auto localTime = std::max(0.0, elapsed - state->program.startTime);
        auto frame = liberafx::gpu::Fluid3DFrame{};
        if (!liberafx::gpu::makeFluid3DFrame(state->program.settings, std::min(delta, localTime), frame))
            return fail(detail, "Godot rejected a Fluid 3D frame delta", Result::InvalidArgument);
        const auto lit = state->light.cells[0] != 0;
        if (state->started && frame.substeps == 0)
        {
            if (lit && relight) impl_->bridge->dispatchLight(state->resources, state->light);
            constexpr auto unit = std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            const auto cleared = impl_->spray(host, *state, unit, 0, detail);
            if (cleared != Result::Ok) return cleared;
            continue;
        }
        // Pushed by (docs/design/fluid-fields.md section 6): this scope's World Fields as of this advance.
        auto words = PackedByteArray{};
        if (state->program.settings.pushedBy >= 0)
        {
            auto scope = SpawnableScope{};
            if (state->program.instanceId != 0)
            {
                scope.kind = SpawnableScopeKind::Instance;
                std::memcpy(scope.containerId, state->program.containerId.data(), 16);
                scope.instanceId = state->program.instanceId;
            }
            const std::uint32_t* data = nullptr;
            auto count = std::size_t{};
            const auto fields = host.worldFieldGpuData(scope, data, count);
            if (fields == Result::Ok && count != 0)
            {
                // #191: the buffer starts at the first frame's size and grows; no frame is dropped.
                if (count > std::numeric_limits<std::uint32_t>::max())
                    return fail(detail, "The World Fields of a Fluid 3D exceed Godot's buffer limit", Result::InsufficientWork);
                const auto reserved = impl_->bridge->reserveWorldFields(state->resources,
                    static_cast<std::uint32_t>(liberafx::world_field_pack::blockWords(data, count)), detail);
                if (reserved != Result::Ok) return reserved;
                if (words.resize(static_cast<std::int64_t>(count * 4)) != OK)
                    return fail(detail, "Could not stage the World Fields of a Fluid 3D", Result::InsufficientWork);
                std::memcpy(words.ptrw(), data, count * 4);
            }
            else if (fields != Result::Ok && fields != Result::InvalidHandle)
                return fail(detail, "Cannot read the World Fields of a Fluid 3D", fields);
            state->resources.worldFieldWords = static_cast<std::uint32_t>(words.size() / 4);
        }
        const auto domainToEffect = effectToWorld.affine_inverse() * domainRelative;
        auto columns = std::array<float, 16>{};
        for (auto row = 0; row < 3; ++row)
        {
            for (auto column = 0; column < 3; ++column) columns[column * 4 + row] = static_cast<float>(domainToEffect.basis.rows[row][column]);
            columns[12 + row] = static_cast<float>(domainToEffect.origin[row]);
        }
        columns[15] = 1;
        state->resources.frame = gpu_detail::fluidGridFrame();
        if (state->resources.fluidField)
        {
            state->resources.fluidField->placement = gpu_detail::rowMajor(columns);
            state->resources.fluidField->frame.store(state->resources.frame);
        }
        if (!state->started)
        {
            // Start: allocation is zeroed; water fills its level and Published holds the first state.
            impl_->bridge->dispatch(state->resources, state->program.settings, state->plan, liberafx::gpu::Fluid3DFrame{}, words, columns);
            state->started = true;
        }
        if (frame.substeps != 0)
            impl_->bridge->dispatch(state->resources, state->program.settings, state->plan, frame, words, columns);
        const auto sprayed = impl_->spray(host, *state, columns, static_cast<double>(frame.stepDelta) * frame.substeps, detail);
        if (sprayed != Result::Ok) return sprayed;
        if (lit) impl_->bridge->dispatchLight(state->resources, state->light);
    }
    return Result::Ok;
}

void PackageFluid3DRenderer::costs(std::uint64_t& bytes, std::uint64_t& dropped) const noexcept
{
    bytes += impl_->reservedBytes;
    dropped += impl_->droppedCount;
}

auto PackageFluid3DRenderer::isEmpty() const noexcept -> bool
{
    return !impl_ || (impl_->active.empty() && impl_->templates.empty());
}

auto PackageFluid3DRenderer::published(const Fluid3DNodeId& node, const Fluid3DNodeId& container, GeneratorInstanceId instance) const -> RID
{
    for (const auto& state : impl_->active)
        if (state->program.nodeId == node && state->program.containerId == container && state->program.instanceId == instance)
            return state->resources.fields[static_cast<std::size_t>(liberafx::gpu::Fluid3DField::Published)];
    return RID{};
}

auto PackageFluid3DRenderer::pointSets() const -> std::vector<std::shared_ptr<fluid3d::SurfaceEvents>>
{
    auto sets = std::vector<std::shared_ptr<fluid3d::SurfaceEvents>>{};
    for (const auto& state : impl_->active)
        sets.insert(sets.end(), state->resources.surfaceEvents.begin(), state->resources.surfaceEvents.end());
    return sets;
}

auto PackageFluid3DRenderer::fillsPointSets() const noexcept -> bool
{
    const auto fills = [](const Fluid3DProgram& program) { return !program.surfaceEvents.empty(); };
    return std::any_of(impl_->active.begin(), impl_->active.end(), [&](const auto& state) { return fills(state->program); }) ||
        std::any_of(impl_->templates.begin(), impl_->templates.end(), [&](const auto& definition) {
            return std::any_of(definition.programs.begin(), definition.programs.end(), fills); });
}

auto PackageFluid3DRenderer::fieldSources() const -> std::vector<Fluid3DFieldSource>
{
    auto sources = std::vector<Fluid3DFieldSource>{};
    for (const auto& state : impl_->active)
        if (state->resources.readback)
            sources.push_back({gpu_detail::fieldSourceId(state->program.containerId, state->program.instanceId, state->program.nodeId),
                &state->program.fieldTags, state->resources.readback, nullptr,
                gpu_detail::fieldSourceScope(state->program.containerId, state->program.instanceId)});
    return sources;
}

auto PackageFluid3DRenderer::fluidFieldSources() const -> std::vector<gpu_detail::FluidFieldSource>
{
    auto sources = std::vector<gpu_detail::FluidFieldSource>{};
    for (const auto& state : impl_->active)
        if (state->resources.fluidField)
            sources.push_back({gpu_detail::fieldSourceId(state->program.containerId, state->program.instanceId, state->program.nodeId),
                state->resources.fluidField, gpu_detail::fieldSourceScope(state->program.containerId, state->program.instanceId)});
    return sources;
}

auto PackageFluid3DRenderer::fieldMapping(const Fluid3DNodeId& node, const Fluid3DNodeId& container, GeneratorInstanceId instance,
    const Transform3D& consumerToWorld, std::array<Vector4, 4>& mapping, String& detail) const -> Result
{
    for (const auto& state : impl_->active)
    {
        if (state->program.nodeId != node || state->program.containerId != container || state->program.instanceId != instance) continue;
        if (std::abs(state->domainRelative.basis.determinant()) < 1e-12)
            return fail(detail, "The Fluid 3D producer has no placement yet", Result::NotReady);
        // Consumer simulation positions to the normalized domain (UE LiberaFluid3DFieldMapping); both relative to O.
        const auto mapped = state->domainRelative.affine_inverse() * consumerToWorld;
        const auto& s = state->program.settings;
        const double extent[3] = {s.domainWidth, s.domainHeight, s.domainDepth};
        for (auto row = 0; row < 3; ++row)
            mapping[row] = Vector4(mapped.basis.rows[row][0] / extent[row], mapped.basis.rows[row][1] / extent[row],
                mapped.basis.rows[row][2] / extent[row], mapped.origin[row] / extent[row]);
        mapping[3] = Vector4(s.width, s.height, s.depth, static_cast<real_t>(liberafx::gpu::fluid3DCellCount(s)));
        return Result::Ok;
    }
    return fail(detail, "The Fluid 3D Field producer is outside this scope", Result::InvalidArgument);
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
void PackageFluid3DRenderer::testFluidFields(Array& out) const
{
    for (const auto& state : impl_->active)
    {
        const auto& field = state->resources.fluidField;
        if (!field) continue;
        auto item = Dictionary{};
        std::lock_guard<std::mutex> guard(field->lock);
        item["kind"] = "Fluid 3D";
        item["tag"] = String::utf8(field->config.tags.front().c_str());
        item["deliveries"] = field->deliveries;
        item["grids"] = field->grids.load();
        item["max_speed"] = field->lastMaxSpeed;
        out.append(item);
    }
}

auto PackageFluid3DRenderer::testReadPublished(Dictionary& out, String& detail) -> Result
{
    if (!Thread::is_main_thread() || impl_->active.empty()) return fail(detail, "No active Fluid 3D volume", Result::NotReady);
    const auto& state = *impl_->active.front();
    auto bytes = std::make_shared<PackedByteArray>();
    const auto published = state.resources.fields[static_cast<std::size_t>(liberafx::gpu::Fluid3DField::Published)];
    auto bridge = impl_->bridge;
    bridge->enqueue([bridge, bytes, published]() {
        if (!bridge->device()) return;
        finishRecordedWork(*bridge->device());
        *bytes = bridge->device()->buffer_get_data(published);
    });
    bridge->sync();
    if (bridge->hasError(detail)) return Result::NotReady;
    const auto& s = state.program.settings;
    if (static_cast<std::uint64_t>(bytes->size()) != liberafx::gpu::fluid3DCellCount(s) * 32)
        return fail(detail, "The Fluid 3D Published readback has an unexpected size");
    out["width"] = static_cast<std::int64_t>(s.width);
    out["height"] = static_cast<std::int64_t>(s.height);
    out["depth"] = static_cast<std::int64_t>(s.depth);
    out["time"] = *state.resources.time;
    // #191: the newest frame's World Field words and the buffer holding them.
    out["world_field_words"] = static_cast<std::int64_t>(state.resources.worldFieldWords);
    out["world_field_capacity"] = static_cast<std::int64_t>(state.resources.worldFieldCapacity);
    out["published"] = bytes->to_float32_array();
    return Result::Ok;
}
#endif

void registerFluid3DClasses()
{
    fluid3d::registerVolumeClasses();
}

} // namespace liberafx::godot_adapter
