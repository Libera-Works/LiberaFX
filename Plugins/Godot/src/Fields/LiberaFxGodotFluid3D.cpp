// PackageFluid3DRenderer: the Fluid 3D domains of a package, their scope instances and pushing Fields.
#include "LiberaFxGodotFluid3D.h"
#include "LiberaFxGodotFluid3DBridge.h"
#include "LiberaFxGodotFluid3DVolume.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaFxGodotSceneLight.h"
#include "LiberaFxGodotWorld.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Renderer/LbWorldLights.h"
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include "../Gpu/LiberaFxGodotTestReadback.h"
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

auto fail(String& target, const String& message, Result result = Result::NotReady) -> Result
{
    target = message;
    return result;
}

struct VolumeState final {
    Fluid3DProgram program;
    Resources resources;
    std::shared_ptr<liberafx::gpu::GpuSystem> system; // of a water that throws points, else null
    EffectMemoryShare memory; // of the others: a system counts by itself
    Transform3D domainToWorld;
    // #144 stage 5: the domain without the instance origin O (relative, like the GPU consumers' Draw Matrices).
    Transform3D domainRelative;
    bool started = false;
    std::uint64_t shape = 0; // of a smoke that stands still (fluid3DNeedsStep)
    std::shared_ptr<fluid3d::VolumeDraw> draw;
    // The light the grid was made with: it is made again after a step or when this changes.
    liberafx::gpu::Fluid3DLightPlan light{};
    std::uint32_t lightMade = 0; // the version of `light` that the grid was made from
    std::unique_ptr<liberafx::draw::BoxLightSelection> lights; // of Light Renderers; null while the fluid takes none
    bool sprayed = false; // #399: the last step may have thrown points, which the next one clears
    bool stopped = false; // #391: off at the quality tier or Feature Level in use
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
    SpawnableHost* host = nullptr; // its graphics memory, for the fluids too
    std::string effectName;
    std::uint64_t reservedBytes = 0;

    // A grid set refused by the pool cap (#123): out stays null and the volume does not run.
    auto createState(const Fluid3DProgram& program, std::unique_ptr<VolumeState>& out, String& detail) -> Result
    {
        const auto bytes = liberafx::gpu::fluidBytes(*program.described);
        auto state = std::make_unique<VolumeState>();
        if (program.described->surfaceEvents.empty())
        {
            auto why = std::string{};
            state->memory = host->takeGraphicsMemory(bytes, 0, effectName, &why);
            if (!state->memory) return fail(detail, String::utf8(why.c_str()), Result::InsufficientWork);
        }
        state->program = program;
        state->program.settings.instanceSeed = program.instanceId == 0 ? host->instanceSeed() : program.instanceSeed;
        const auto result = bridge->allocate(state->program.settings, program.described, state->resources, detail);
        if (result == fluid3d::kLbDroppedByPool)
        {
            host->fluidLeftOut(liberafx::gpu::fluidGridKey(program.settings), fluid_pool::capacity());
            detail = String{};
            return Result::Ok;
        }
        if (result != Result::Ok) return result;
        state->resources.fluidField = gpu_detail::makeFluidField(program.described->field);
        if (program.described->fieldSource) // its points are in effect world already
        {
            state->resources.cells = std::make_shared<gpu_detail::HostSource>();
            state->resources.cells->source = liberafx::gpu::GpuSource::points(liberafx::gpu::loneReadbacks(), *program.described->fieldSource);
        }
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
        reservedBytes -= liberafx::gpu::fluidBytes(*state->program.described);
        state.reset();
    }

    // The light on this fluid now; a box without volume keeps the last one.
    void updateLight(VolumeState& state, const Transform3D& domainToWorld, double time)
    {
        const auto& settings = state.program.settings;
        if (!liberafx::gpu::fluid3DLit(settings)) return;
        auto scene = liberafx::SceneLight{};
        auto* node = Object::cast_to<Node>(ObjectDB::get_instance(ObjectID(owner)));
        auto* viewport = node && node->is_inside_tree() ? node->get_viewport() : nullptr;
        if (state.program.settings.light.source == 1 && viewport) scene = fluid3d::sceneLight(*node, *viewport);
        const auto& b = domainToWorld.basis.rows;
        const auto& o = domainToWorld.origin;
        const double box[]{b[0][0], b[0][1], b[0][2], o.x, b[1][0], b[1][1], b[1][2], o.y, b[2][0], b[2][1], b[2][2], o.z, 0, 0, 0, 1};
        const draw::BoxLights* lights = nullptr;
        if (node && liberafx::gpu::fluid3DWantsEffectLights(settings))
        {
            if (!state.lights) state.lights = std::make_unique<draw::BoxLightSelection>();
            const auto without = liberafx::gpu::fluid3DLeavesOut(settings, owner); // the player, as lightPlayOf
            lights = &state.lights->update(lightWorldOf(*node), without, box, {settings.domainWidth, settings.domainHeight, settings.domainDepth}, time);
        }
        liberafx::gpu::updateFluid3DLight(settings, scene, box, state.light, lights);
    }

    auto sight(const Fluid3DProgram& program) const -> fluid3d::VolumeSight
    {
        const auto* node = Object::cast_to<Node>(ObjectDB::get_instance(ObjectID(owner)));
        const auto world = node ? worldOf(*node) : Ref<World3D>{};
        return {world.is_valid() ? static_cast<std::uint64_t>(world->get_scenario().get_id()) : 0, program.layer};
    }

    void makeLight(VolumeState& state)
    {
        bridge->dispatchLight(state.resources, state.light);
        state.lightMade = state.light.version;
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
    SpawnableHost& host, const std::string& effectName, std::unique_ptr<PackageFluid3DRenderer>& out, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || out) return fail(detail, "Godot Fluid 3D must be created on the main thread", Result::InvalidArgument);
    auto total = rootPrograms.size();
    for (const auto& definition : templates) total += definition.programs.size();
    if (total == 0) return Result::Ok;
    const auto valid = [](const Fluid3DProgram& program) { return liberafx::gpu::validFluid3DSettings(program.settings); };
    if (!std::all_of(rootPrograms.begin(), rootPrograms.end(), valid))
        return fail(detail, "Invalid Godot Fluid 3D settings", Result::UnsupportedBinary);
    for (const auto& definition : templates)
        if (!std::all_of(definition.programs.begin(), definition.programs.end(), valid))
            return fail(detail, "Invalid Godot Fluid 3D settings", Result::UnsupportedBinary);
    auto impl = std::make_unique<Impl>();
    impl->host = &host;
    impl->effectName = effectName;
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

auto PackageFluid3DRenderer::addSystems(SpawnableHost& host, const std::string& effectName, String& detail) -> Result
{
    for (auto& state : impl_->active)
    {
        const auto& program = state->program;
        if (state->system || program.described->surfaceEvents.empty()) continue;
        auto system = liberafx::gpu::GpuSystem::create(program.payload, liberafx::gpu::GpuSystemKind::Fluid3D,
            static_cast<std::uint32_t>(program.described.get() - program.payload->fluids3D.data()), 0);
        auto scope = SpawnableScope{};
        if (program.instanceId != 0) scope = {SpawnableScopeKind::Instance, {}, program.instanceId};
        std::copy(program.containerId.begin(), program.containerId.end(), scope.containerId);
        auto why = std::string{};
        const auto added = host.addGpuSystem(system, scope, effectName, &why);
        if (added == Result::InvalidHandle) continue; // over already: its end is among the events
        if (added != Result::Ok) return fail(detail, String::utf8(why.c_str()), added);
        state->system = std::move(system);
    }
    return Result::Ok;
}

auto PackageFluid3DRenderer::drawnLayers() const -> std::uint32_t
{
    auto layers = 0u;
    for (const auto& state : impl_->active) layers |= state->program.layer;
    return layers;
}

auto PackageFluid3DRenderer::advance(SpawnableHost& host, double elapsed, double delta, std::uint32_t step, int fixedStep, String& detail) -> Result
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
        // Only the box may be without volume (a fluid grows from scale 0), not the effect's own basis.
        if (std::abs(effectToWorld.basis.determinant()) < 1e-12)
            return fail(detail, "Fluid 3D needs an invertible effect basis", Result::InvalidArgument);
        state->domainToWorld = domainToWorld;
        state->domainRelative = domainRelative;
        const auto domainToEffect = effectToWorld.affine_inverse() * domainRelative;
        auto columns = std::array<float, 16>{};
        for (auto row = 0; row < 3; ++row)
        {
            for (auto column = 0; column < 3; ++column) columns[column * 4 + row] = static_cast<float>(domainToEffect.basis.rows[row][column]);
            columns[12 + row] = static_cast<float>(domainToEffect.origin[row]);
        }
        columns[15] = 1;
        // A fluid that is off or takes no step is a Field source where it stands, too.
        for (auto* field : {static_cast<gpu_detail::HostSource*>(state->resources.fluidField.get()), state->resources.cells.get()})
            if (field)
                if (const auto added = field->add(host, state->program.containerId, state->program.instanceId, state->program.nodeId, detail); added != Result::Ok) return added;
        if (state->resources.fluidField) state->resources.fluidField->source->place(gpu_detail::rowMajor(columns).data());
        impl_->updateLight(*state, domainToWorld, elapsed);
        const auto stopped = host.gpuSystemStopped(state->program.instanceId == 0 ? nullptr : state->program.containerId.data(),
            state->program.nodeId.data());
        state->draw->update(domainToWorld, visible && !stopped, impl_->sight(state->program), state->light.draw);
        if (stopped)
        {
            if (!state->stopped) impl_->bridge->stop(state->resources, state->program.settings);
            state->stopped = true;
            state->started = state->sprayed = false;
            state->shape = 0;
            continue;
        }
        state->stopped = false;
        if (state->resources.simulation->heldBack.exchange(false)) host.fluidHeldBack(liberafx::gpu::fluidGridKey(state->program.settings));
        const auto stepped = gpu_detail::fluidStepSeconds(host, state->program.containerId, state->program.instanceId, fixedStep, elapsed, delta,
            state->program.startTime);
        const auto lit = state->light.cells[0] != 0;
        const auto seed = state->program.settings.instanceSeed;
        if (state->started && stepped <= 0)
        {
            if (lit && state->lightMade != state->light.version) impl_->makeLight(*state);
            if (std::exchange(state->sprayed, false)) impl_->bridge->step(state->resources, state->program.settings, 0, seed, {}, columns);
            continue;
        }
        // Pushed by (docs/design/fluid-fields.md section 6) and Filled by: this scope's World Fields as of this advance.
        auto words = PackedByteArray{};
        if (state->program.settings.pushedBy >= 0 || state->program.settings.filledBy >= 0)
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
            const auto fields = host.worldFieldGpuData(scope, -1, data, count);
            if (stepped > 0)
            {
                const auto rows = gpu_detail::rowMajor(columns);
                float placed[16];
                for (auto index = std::size_t{}; index < rows.size(); ++index) placed[index] = static_cast<float>(rows[index]);
                if (!liberafx::gpu_work::fluid3DNeedsStep(state->shape, state->program.settings, data, count, placed) && state->started)
                {
                    if (lit && state->lightMade != state->light.version) impl_->makeLight(*state);
                    continue;
                }
            }
            if (fields == Result::Ok && count != 0)
            {
                if (words.resize(static_cast<std::int64_t>(count * 4)) != OK)
                    return fail(detail, "Could not stage the World Fields of a Fluid 3D", Result::InsufficientWork);
                std::memcpy(words.ptrw(), data, count * 4);
            }
            else if (fields != Result::Ok && fields != Result::InvalidHandle)
                return fail(detail, "Cannot read the World Fields of a Fluid 3D", fields);
            state->resources.worldFieldWords = static_cast<std::uint32_t>(words.size() / 4);
        }
        state->resources.frame = gpu_detail::fluidGridFrame();
        state->resources.picture = gpu_detail::fluidPicture();
        if (state->resources.fluidField) state->resources.fluidField->frame.store(state->resources.frame);
        impl_->bridge->step(state->resources, state->program.settings, stepped, seed, words, columns);
        state->started = true;
        state->sprayed = stepped > 0 && !state->resources.surfaceEvents.empty();
        if (lit) impl_->makeLight(*state);
    }
    return Result::Ok;
}

void PackageFluid3DRenderer::costs(std::uint64_t& bytes) const noexcept
{
    bytes += impl_->reservedBytes;
}

auto PackageFluid3DRenderer::isEmpty() const noexcept -> bool
{
    return !impl_ || (impl_->active.empty() && impl_->templates.empty());
}

auto PackageFluid3DRenderer::pointSets() const -> std::vector<std::shared_ptr<fluid3d::SurfaceEvents>>
{
    auto sets = std::vector<std::shared_ptr<fluid3d::SurfaceEvents>>{};
    for (const auto& state : impl_->active)
        sets.insert(sets.end(), state->resources.surfaceEvents.begin(), state->resources.surfaceEvents.end());
    return sets;
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
void PackageFluid3DRenderer::testFluidTimes(Array& out) const
{
    impl_->bridge->sync();
    for (const auto& state : impl_->active) out.append(state->resources.simulation->work.time);
}

void PackageFluid3DRenderer::testFluidFields(Array& out) const
{
    for (const auto& state : impl_->active)
    {
        const auto& field = state->resources.fluidField;
        const auto& points = state->resources.cells;
        if (!field && !points) continue;
        auto item = Dictionary{};
        item["kind"] = "Fluid 3D";
        if (points) item["points"] = static_cast<int>(points->source->counts().deliveries);
        if (!field)
        {
            out.append(item);
            continue;
        }
        item["tag"] = String::utf8(state->program.described->field.tags.front().c_str());
        item["deliveries"] = static_cast<int>(field->source->counts().deliveries);
        item["grids"] = field->grids.load();
        item["max_speed"] = field->source->fastest();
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
    out["time"] = state.resources.simulation->work.time;
    // #191: the newest frame's World Field words and the buffer holding them.
    out["world_field_words"] = static_cast<std::int64_t>(state.resources.worldFieldWords);
    out["world_field_capacity"] = static_cast<std::int64_t>(state.resources.simulation->worldFields.capacity);
    out["published"] = bytes->to_float32_array();
    return Result::Ok;
}
#endif

void registerFluid3DClasses()
{
    fluid3d::registerVolumeClasses();
}

} // namespace liberafx::godot_adapter
