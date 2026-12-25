// PackageFluid2DRenderer: Fluid 2D domains of a package, their scopes, presentation and test controls.
#include "LiberaFxGodotFluid2DBridge.h"
#include "../Renderer/LiberaFxGodotWorld.h"
#include "LiberaFxGodotGpuFieldReadback.h"
#include <cstring>
#include <godot_cpp/variant/utility_functions.hpp>

namespace liberafx::godot_adapter {
namespace detail {

// The surface look is the shader SDK module fluid-2d-shading (LiberaFluid2DShading.h), placed
// between the uniforms and the stage functions. Godot is Y up; NORMAL and VIEW are in view space.
constexpr auto fluidSpatialHead = R"(
shader_type spatial;
render_mode unshaded, cull_disabled, shadows_disabled, depth_draw_never, blend_premul_alpha;
uniform sampler2D fluid_texture : filter_linear, repeat_disable;
uniform sampler2D fluid_fields : filter_linear, repeat_disable;
uniform int model_id = 0;
uniform float initial_depth = 0.25;
uniform float ignition_temperature = 0.5;
uniform float height_scale = 1.0;
uniform vec2 domain_size = vec2(1.0);
uniform vec2 field_texel = vec2(0.0078125);
uniform mat3 effect_to_world = mat3(1.0);
)";
constexpr auto fluidSpatialStages = R"(
float depth_at(vec2 uv) { return textureLod(fluid_fields, clamp(uv, vec2(0), vec2(1)), 0.0).b; }
void vertex() {
    if (model_id == 2) {
        vec2 uv = vec2(UV.x, 1.0 - UV.y);
        VERTEX.y += (depth_at(uv) - initial_depth) * height_scale;
        vec2 slope = LiberaFluid2DSlope(depth_at(uv - vec2(field_texel.x, 0.0)), depth_at(uv + vec2(field_texel.x, 0.0)),
            depth_at(uv - vec2(0.0, field_texel.y)), depth_at(uv + vec2(0.0, field_texel.y)), field_texel, domain_size);
        NORMAL = normalize(vec3(-slope.x, 1.0, -slope.y));
    }
}

void fragment() {
    vec2 uv = vec2(UV.x, 1.0 - UV.y);
    vec3 light_direction = normalize(mat3(VIEW_MATRIX) * (effect_to_world * LiberaFluid2DLight()));
    // Toward the viewer. Godot's VIEW points at the camera's position, also when an orthographic camera's rays are parallel.
    vec3 view = PROJECTION_MATRIX[3][3] == 0.0 ? VIEW : vec3(0.0, 0.0, 1.0);
    // Godot turns NORMAL round on a back face; the shading wants the side of the height, as in the other engines.
    vec3 normal = normalize(FRONT_FACING ? NORMAL : -NORMAL);
    vec4 shaded = LiberaFluid2DShade(texture(fluid_texture, uv), texture(fluid_fields, uv), uint(model_id),
        ignition_temperature, normal, view, light_direction);
    ALBEDO = shaded.rgb;
    ALPHA = shaded.a;
}
)";

struct FluidState final {
    Fluid2DProgram program;
    Fluid2DPlan plan{};
    FluidResources resources;
    Ref<Texture2DRD> texture;
    Ref<Texture2DRD> fieldTexture;
    Ref<Texture2DRD> colorTexture;
    Ref<Mesh> mesh;
    Ref<ShaderMaterial> material;
    Transform3D drawTransform; // Host world: the Draw Matrix (identity when unconnected) under the coordinate basis.
    // #144 stage 5: the same without the instance origin O (relative, like the GPU consumers' Draw Matrices).
    Transform3D drawRelative;
    Basis lightAxes; // What the material has: effect axes to world, for the light of the shading.
    RID drawItem;
    bool stopped = false; // #391: off at the quality tier or Feature Level in use
};

auto transformFromRows(const std::array<std::array<double, 4>, 4>& matrix,
    Transform3D& output, String& detail) -> Result
{
    for (const auto& row : matrix) {
        for (const auto value : row) {
            if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
                return error(detail, "Fluid2D transform contains a nonfinite or out-of-range value",
                    Result::NonFinite);
            }
        }
    }
    if (std::abs(matrix[3][0]) > 1e-5 || std::abs(matrix[3][1]) > 1e-5 ||
        std::abs(matrix[3][2]) > 1e-5 || std::abs(matrix[3][3] - 1.0) > 1e-5) {
        return error(detail, "Fluid2D transform must be affine", Result::InvalidArgument);
    }
    const auto real = [](double value) { return static_cast<real_t>(value); };
    const auto basis = Basis(
        Vector3(real(matrix[0][0]), real(matrix[1][0]), real(matrix[2][0])),
        Vector3(real(matrix[0][1]), real(matrix[1][1]), real(matrix[2][1])),
        Vector3(real(matrix[0][2]), real(matrix[1][2]), real(matrix[2][2])));
    output = Transform3D(basis,
        Vector3(real(matrix[0][3]), real(matrix[1][3]), real(matrix[2][3])));
    return Result::Ok;
}

// #144 stage 5: effectOrigin (the instance origin O, null = none) places the surface in the host world; without it the
// transform stays relative to O (the effect-space placement the World Field mapping needs).
auto transformFor(SpawnableHost& host, const Fluid2DProgram& program,
    Transform3D& output, String& detail, const double* effectOrigin = nullptr) -> Result
{
    auto matrix = std::array<std::array<double, 4>, 4>{};
    if (program.hasMatrix) {
        for (auto row = 0u; row < 4; ++row) {
            auto width = std::uint8_t{};
            const auto result = program.instanceId == 0
                ? host.rootValue(program.matrixRows[row].data(), matrix[row].data(), width)
                : host.childValue(program.containerId.data(), program.instanceId,
                    program.matrixRows[row].data(), matrix[row].data(), width);
            if (result != Result::Ok || width != 4) {
                return error(detail, "Could not read the Fluid2D transform from its execution scope",
                    Result::InvalidValueType);
            }
        }
    } else {
        matrix = {{
            {{1, 0, 0, 0}},
            {{0, 1, 0, 0}},
            {{0, 0, 1, 0}},
            {{0, 0, 0, 1}}
        }};
    }
    const auto result = transformFromRows(matrix, output, detail);
    return result == Result::Ok ? effectToHost(host.coordinateBasis(), output, output, effectOrigin) : result;
}

}
using namespace detail;

void registerFluid2DClasses()
{
    ClassDB::register_internal_class<GpuRenderTaskQueue>();
    ClassDB::register_internal_class<FluidRenderBridge>();
    ClassDB::register_internal_class<FluidRenderScopeNode>();
}

void FluidRenderScopeNode::setRenderer(PackageFluid2DRenderer* renderer)
{
    renderer_ = renderer;
    set_notify_transform(renderer != nullptr);
    set_process_mode(Node::PROCESS_MODE_ALWAYS);
    set_process_internal(renderer != nullptr);
}

void FluidRenderScopeNode::_notification(int what)
{
    if (!renderer_) {
        return;
    }
    if (what == NOTIFICATION_INTERNAL_PROCESS || what == NOTIFICATION_TRANSFORM_CHANGED ||
        what == NOTIFICATION_VISIBILITY_CHANGED || what == NOTIFICATION_ENTER_WORLD) {
        renderer_->synchronizePresentation();
    } else if (what == NOTIFICATION_EXIT_WORLD || what == NOTIFICATION_EXIT_TREE) {
        renderer_->synchronizePresentation(true);
    }
}

struct PackageFluid2DRenderer::Impl {
    Ref<FluidRenderBridge> bridge;
    std::vector<Fluid2DTemplate> templates;
    std::vector<std::unique_ptr<FluidState>> active;
    Ref<Shader> shader;
    std::uint64_t rootNodeId = 0;
    RenderingServer* server = nullptr;
    std::uint64_t reservedBytes = 0;
    bool reportedDrop = false;
    std::uint64_t droppedCount = 0; // #128: every dropped fluid, for the effect statistics
    std::vector<std::pair<Ref<Texture2D>, RID>> maps; // the textures of the Flow Maps, each uploaded once

    // A Flow Map stands still once it was read, so only the other fluids count against the number that may step.
    static auto steps(const Fluid2DProgram& program) -> bool { return program.settings.model != 4; }
    static auto stepping(const std::vector<Fluid2DProgram>& programs) -> std::size_t
    {
        return static_cast<std::size_t>(std::count_if(programs.begin(), programs.end(), steps));
    }

    auto mapOf(const Fluid2DProgram& program, RID& output, String& detail) -> Result
    {
        if (steps(program)) return Result::Ok;
        const auto known = std::find_if(maps.begin(), maps.end(), [&](const auto& item) { return item.first == program.texture; });
        if (known == maps.end())
        {
            const auto result = bridge->uploadMap(program.texture, output, detail);
            if (result == Result::Ok) maps.emplace_back(program.texture, output);
            return result;
        }
        output = known->second;
        return Result::Ok;
    }

    // A grid set refused by the pool cap (#123): output stays null and the fluid does not run.
    auto createState(const Fluid2DProgram& program, std::unique_ptr<FluidState>& output,
        String& detail) -> Result
    {
        const auto bytes = static_cast<std::uint64_t>(program.settings.width) * program.settings.height * 144;
        if (bytes > 256ull * 1024 * 1024 - reservedBytes)
        {
            return error(detail, "Active Fluid2D storage exceeds the 256 MiB effect budget", Result::InsufficientWork);
        }
        auto state = std::make_unique<FluidState>();
        state->program = program;
        if (!liberafx::gpu::makeFluid2DPlan(program.settings, state->plan)) {
            return error(detail, "Invalid Fluid2D settings or dispatch plan", Result::InvalidArgument);
        }
        auto map = RID{};
        if (const auto uploaded = mapOf(program, map, detail); uploaded != Result::Ok) return uploaded;
        const auto result = bridge->allocate(program.settings, state->plan, state->resources, detail, map);
        if (result == kLbFluid2DDroppedByPool) {
            if (!reportedDrop) {
                UtilityFunctions::push_warning("LIBERA FX: a Fluid 2D domain was dropped: ", detail,
                    ". Raise fluidMemoryMiB or use smaller grids.");
            }
            reportedDrop = true;
            ++droppedCount;
            detail = String{};
            return Result::Ok;
        }
        if (result != Result::Ok) {
            return result;
        }
        state->texture.instantiate();
        state->texture->set_texture_rd_rid(state->resources.output);
        state->fieldTexture.instantiate();
        state->fieldTexture->set_texture_rd_rid(state->resources.fieldOutput);
        state->colorTexture.instantiate(); state->colorTexture->set_texture_rd_rid(state->resources.colorOutput);
        state->resources.fluidField = gpu_detail::makeFluidFieldReadback(program.fluidField);
        reservedBytes += bytes;
        output = std::move(state);
        return Result::Ok;
    }

    auto attachState(FluidRenderScopeNode& root, FluidState& state, String& detail) -> Result
    {
        if (!state.program.automaticPlane)
        {
            return Result::Ok;
        }
        if (state.drawItem.is_valid()) {
            return error(detail, "Fluid2D draw item is already attached", Result::Busy);
        }
        const auto width = state.program.settings.domainWidth * state.program.sizeScale;
        const auto height = state.program.settings.domainHeight * state.program.sizeScale;
        if (!std::isfinite(width) || !std::isfinite(height) ||
            width <= 0 || height <= 0 ||
            width > std::numeric_limits<float>::max() || height > std::numeric_limits<float>::max()) {
            return error(detail, "Fluid2D output size is outside Godot's 3D mesh range",
                Result::InvalidArgument);
        }
        state.material.instantiate();
        if (state.material.is_null() || shader.is_null()) {
            return error(detail, "Godot could not create the Fluid2D spatial material and plane");
        }
        state.material->set_shader(shader);
        state.material->set_shader_parameter("fluid_texture", state.texture);
        state.material->set_shader_parameter("fluid_fields", state.fieldTexture);
        state.material->set_shader_parameter("model_id", static_cast<int>(state.program.settings.model));
        state.material->set_shader_parameter("initial_depth", state.program.settings.initialWaterDepth);
        state.material->set_shader_parameter("ignition_temperature", state.program.settings.ignitionTemperature);
        state.material->set_shader_parameter("height_scale", state.program.sizeScale);
        state.material->set_shader_parameter("domain_size", Vector2(state.program.settings.domainWidth, state.program.settings.domainHeight));
        state.material->set_shader_parameter("field_texel", Vector2(1.0 / state.program.settings.width, 1.0 / state.program.settings.height));
        if (state.program.settings.model == 2)
        {
            auto mesh = Ref<ArrayMesh>{}; mesh.instantiate();
            auto vertices = PackedVector3Array{}; auto uv = PackedVector2Array{}; auto indices = PackedInt32Array{};
            const auto columns = std::min(state.program.settings.width - 1, 128u);
            const auto rows = std::min(state.program.settings.height - 1, 128u);
            for (auto y = 0u; y <= rows; ++y)
                for (auto x = 0u; x <= columns; ++x)
                {
                    const auto u = static_cast<real_t>(x) / columns, v = static_cast<real_t>(y) / rows;
                    vertices.append(Vector3((u - .5) * width, 0, (v - .5) * height));
                    uv.append(Vector2(u, 1.0 - v));
                }
            for (auto y = 0u; y < rows; ++y)
                for (auto x = 0u; x < columns; ++x)
                {
                    const auto index = y * (columns + 1) + x;
                    for (const auto vertex : {index, index + columns + 1, index + 1, index + 1, index + columns + 1, index + columns + 2})
                    {
                        indices.append(static_cast<int>(vertex));
                    }
                }
            auto arrays = Array{}; arrays.resize(Mesh::ARRAY_MAX);
            arrays[Mesh::ARRAY_VERTEX] = vertices; arrays[Mesh::ARRAY_TEX_UV] = uv; arrays[Mesh::ARRAY_INDEX] = indices;
            mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
            mesh->surface_set_material(0, state.material);
            const auto depth = state.program.settings.initialWaterDepth * state.program.sizeScale;
            mesh->set_custom_aabb(AABB(Vector3(-width * .5, -depth, -height * .5), Vector3(width, depth * 16, height)));
            state.mesh = mesh;
        }
        else
        {
            auto mesh = Ref<QuadMesh>{}; mesh.instantiate();
            mesh->set_size(Vector2(static_cast<real_t>(width), static_cast<real_t>(height)));
            mesh->set_material(state.material); state.mesh = mesh;
        }
        state.drawItem = server->instance_create();
        if (!state.drawItem.is_valid()) {
            return error(detail, "Godot could not create a Fluid2D 3D rendering instance");
        }
        server->instance_set_base(state.drawItem, state.mesh->get_rid());
        const auto world = worldOf(root);
        server->instance_set_scenario(state.drawItem,
            world.is_valid() ? world->get_scenario() : RID{});
        server->instance_set_transform(state.drawItem, state.drawTransform);
        server->instance_geometry_set_cast_shadows_setting(state.drawItem,
            RenderingServer::SHADOW_CASTING_SETTING_OFF);
        server->instance_set_visible(state.drawItem, false);
        return Result::Ok;
    }

    void releaseState(std::unique_ptr<FluidState>& state)
    {
        if (!state) {
            return;
        }
        if (state->drawItem.is_valid() && server) {
            server->free_rid(state->drawItem);
            state->drawItem = RID{};
        }
        if (state->texture.is_valid()) {
            state->texture->set_texture_rd_rid(RID{});
            state->texture.unref();
        }
        for (auto* texture : {&state->fieldTexture, &state->colorTexture})
        {
            if (texture->is_valid())
            {
                (*texture)->set_texture_rd_rid(RID{});
                texture->unref();
            }
        }
        auto detail = String{};
        bridge->release(std::move(state->resources), detail);
        reservedBytes -= static_cast<std::uint64_t>(state->program.settings.width) * state->program.settings.height * 144;
        state.reset();
    }

    ~Impl()
    {
        auto* root = rootNodeId != 0
            ? Object::cast_to<FluidRenderScopeNode>(ObjectDB::get_instance(rootNodeId))
            : nullptr;
        if (root) {
            root->setRenderer(nullptr);
            root->hide();
        }
        for (auto& state : active) {
            releaseState(state);
        }
        if (!maps.empty()) {
            auto rids = std::vector<RID>{};
            for (const auto& map : maps) rids.push_back(map.second);
            bridge->releaseMaps(std::move(rids));
        }
        if (root) {
            root->queue_free();
        }
        // The bridge is shared (sharedFluid2DBridge); it is released at extension uninitialize.
        bridge.unref();
    }
};

PackageFluid2DRenderer::PackageFluid2DRenderer(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

PackageFluid2DRenderer::~PackageFluid2DRenderer() = default;

auto PackageFluid2DRenderer::create(std::vector<Fluid2DProgram> rootPrograms,
    std::vector<Fluid2DTemplate> templates,
    std::unique_ptr<PackageFluid2DRenderer>& out, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || out) {
        return error(detail, "Godot Fluid2D must be created on the main thread",
            Result::InvalidArgument);
    }
    auto total = rootPrograms.size();
    for (const auto& definition : templates) {
        total += definition.programs.size();
    }
    if (total == 0) {
        return Result::Ok;
    }
    if (Impl::stepping(rootPrograms) > kLbMaximumActiveFluids) {
        return error(detail, "A Godot Fluid2D root scope can contain at most 16 fluid programs",
            Result::UnsupportedBinary);
    }
    for (const auto& program : rootPrograms) {
        if (!liberafx::gpu::validFluid2DSettings(program.settings) ||
            !std::isfinite(program.sizeScale) || program.sizeScale <= 0 ||
            program.sizeScale > 10000) {
            return error(detail, "Invalid Godot Fluid2D settings or renderer size",
                Result::InvalidArgument);
        }
    }
    for (const auto& definition : templates) {
        if (Impl::stepping(definition.programs) > kLbMaximumActiveFluids) {
            return error(detail, "A Godot Fluid2D Spawnable scope can contain at most 16 fluid programs",
                Result::UnsupportedBinary);
        }
        for (const auto& program : definition.programs) {
            if (!liberafx::gpu::validFluid2DSettings(program.settings) ||
                !std::isfinite(program.sizeScale) || program.sizeScale <= 0 ||
                program.sizeScale > 10000) {
                return error(detail, "Invalid Godot Fluid2D settings or renderer size",
                    Result::InvalidArgument);
            }
        }
    }

    auto impl = std::make_unique<Impl>();
    impl->server = RenderingServer::get_singleton();
    if (!impl->server) {
        return error(detail, "Godot RenderingServer is unavailable", Result::NotReady);
    }
    impl->templates = std::move(templates);
    auto result = sharedFluid2DBridge(impl->bridge, detail);
    if (result != Result::Ok) {
        return result;
    }
    for (const auto& program : rootPrograms) {
        std::unique_ptr<FluidState> state;
        result = impl->createState(program, state, detail);
        if (result != Result::Ok) {
            return result;
        }
        if (state) {
            impl->active.push_back(std::move(state));
        }
    }
    // Now, so that no Spawnable Group waits for its texture in the middle of the play.
    for (const auto& definition : impl->templates) {
        for (const auto& program : definition.programs) {
            auto map = RID{};
            if (result = impl->mapOf(program, map, detail); result != Result::Ok) return result;
        }
    }
    out = std::unique_ptr<PackageFluid2DRenderer>(
        new PackageFluid2DRenderer(std::move(impl)));
    return Result::Ok;
}

auto PackageFluid2DRenderer::attach(Node& owner, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || !owner.is_inside_tree() || impl_->rootNodeId != 0) {
        return error(detail, "Godot Fluid2D requires an active scene owner on the main thread");
    }
    if (impl_->active.empty() && impl_->templates.empty()) {
        return Result::Ok;
    }
    impl_->shader.instantiate();
    if (impl_->shader.is_null()) {
        return error(detail, "Godot could not create the Fluid2D spatial shader");
    }
    impl_->shader->set_code(String(String(fluidSpatialHead) + liberafx::gpu::shaders::kLbFluid2DShading + fluidSpatialStages));
    auto* root = memnew(FluidRenderScopeNode);
    auto rootName = String("LiberaFxFluid2DRoot");
    auto suffix = std::uint64_t{2};
    while (owner.has_node(NodePath(rootName))) {
        rootName = "LiberaFxFluid2DRoot_" + String::num_uint64(suffix++);
    }
    root->set_name(rootName);
    const auto id = root->get_instance_id();
    owner.add_child(root, true);
    auto* attached = Object::cast_to<FluidRenderScopeNode>(ObjectDB::get_instance(id));
    if (!attached || attached->get_parent() != &owner) {
        if (attached) {
            attached->hide();
            attached->queue_free();
        }
        return error(detail, "Godot could not attach the Fluid2D 3D scope");
    }
    const auto world = worldOf(*attached);
    if (!world.is_valid() || !world->get_scenario().is_valid()) {
        if (auto* parent = attached->get_parent()) {
            parent->remove_child(attached);
        }
        attached->queue_free();
        return error(detail, "Godot Fluid2D requires an active World3D scenario for spatial output");
    }
    impl_->rootNodeId = id;
    attached->setRenderer(this);
    for (auto& state : impl_->active) {
        const auto result = impl_->attachState(*attached, *state, detail);
        if (result != Result::Ok) {
            attached->setRenderer(nullptr);
            if (auto* parent = attached->get_parent()) {
                parent->remove_child(attached);
            }
            attached->queue_free();
            impl_->rootNodeId = 0;
            return result;
        }
    }
    synchronizePresentation();
    return Result::Ok;
}

auto PackageFluid2DRenderer::handleEvent(const SpawnableHostEvent& event, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread()) {
        return error(detail, "Godot Fluid2D lifecycle events must run on the main thread",
            Result::InvalidArgument);
    }
    auto containerId = FluidNodeId{};
    std::copy_n(event.containerId, containerId.size(), containerId.data());
    const auto matches = [&](const auto& state) {
        return state->program.instanceId == event.instanceId &&
            state->program.containerId == containerId;
    };
    if (event.kind == SpawnableHostEventKind::Spawn) {
        const auto definition = std::find_if(impl_->templates.begin(), impl_->templates.end(),
            [&](const auto& item) { return item.containerId == containerId; });
        if (definition == impl_->templates.end()) {
            return Result::Ok;
        }
        const auto active = static_cast<std::size_t>(std::count_if(impl_->active.begin(), impl_->active.end(),
            [](const auto& state) { return Impl::steps(state->program); }));
        if (active + Impl::stepping(definition->programs) > kLbMaximumActiveFluids) {
            return error(detail, "Godot Fluid2D supports at most 16 active root and Spawnable programs",
                Result::InsufficientWork);
        }
        auto* root = Object::cast_to<FluidRenderScopeNode>(ObjectDB::get_instance(impl_->rootNodeId));
        if (!root || event.instanceId == 0 || !std::isfinite(event.time) ||
            std::any_of(impl_->active.begin(), impl_->active.end(), matches)) {
            return error(detail, "Invalid or duplicate Godot Fluid2D Spawnable instance",
                Result::InvalidArgument);
        }
        auto added = std::vector<std::unique_ptr<FluidState>>{};
        for (const auto& source : definition->programs) {
            auto program = source;
            program.containerId = containerId;
            program.instanceId = event.instanceId;
            program.startTime = event.time;
            std::unique_ptr<FluidState> state;
            auto result = impl_->createState(program, state, detail);
            if (result != Result::Ok) {
                for (auto& created : added) {
                    impl_->releaseState(created);
                }
                return result;
            }
            if (!state) {
                continue;
            }
            result = impl_->attachState(*root, *state, detail);
            if (result != Result::Ok) {
                impl_->releaseState(state);
                for (auto& created : added) {
                    impl_->releaseState(created);
                }
                return result;
            }
            added.push_back(std::move(state));
        }
        for (auto& state : added) {
            impl_->active.push_back(std::move(state));
        }
        return Result::Ok;
    }
    if (event.kind == SpawnableHostEventKind::Stop ||
        event.kind == SpawnableHostEventKind::Destroy ||
        event.kind == SpawnableHostEventKind::ForceTerminated) {
        const auto all = event.kind == SpawnableHostEventKind::ForceTerminated && event.instanceId == 0;
        auto retired = std::remove_if(impl_->active.begin(), impl_->active.end(), [&](auto& state) {
            if (!all && !matches(state)) {
                return false;
            }
            impl_->releaseState(state);
            return true;
        });
        impl_->active.erase(retired, impl_->active.end());
    }
    return Result::Ok;
}

auto PackageFluid2DRenderer::lastStep() const noexcept -> std::uint32_t
{
    auto last = 0u;
    for (const auto& state : impl_->active) {
        last = std::max(last, state->program.settings.stepOrder);
    }
    return last;
}

auto PackageFluid2DRenderer::advance(SpawnableHost& host, double elapsed, double delta,
    std::uint32_t step, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || !std::isfinite(elapsed) || elapsed < 0 ||
        !std::isfinite(delta) || delta < 0) {
        return error(detail, "Invalid Godot Fluid2D frame time", Result::InvalidArgument);
    }
    if (impl_->bridge->hasError(detail)) {
        return Result::NotReady;
    }
    for (const auto& state : impl_->active) {
        if (state->program.settings.stepOrder != step) {
            continue;
        }
        auto transform = Transform3D{};
        const auto origin = effectOriginOf(host);
        auto result = transformFor(host, state->program, transform, detail, origin.data());
        if (result != Result::Ok) {
            return result;
        }
        state->drawTransform = transform;
        result = transformFor(host, state->program, state->drawRelative, detail);
        if (result != Result::Ok) {
            return result;
        }
        // Before the ways out below: every fluid has a light, also one that no Field pushes.
        auto effectToWorld = Transform3D{};
        effectToHost(host.coordinateBasis(), Transform3D{}, effectToWorld);
        if (state->material.is_valid() && state->lightAxes != effectToWorld.basis) {
            state->lightAxes = effectToWorld.basis;
            state->material->set_shader_parameter("effect_to_world", state->lightAxes);
        }
        const auto stopped = host.gpuSystemStopped(state->program.instanceId == 0 ? nullptr : state->program.containerId.data(),
            state->program.nodeId.data());
        if (stopped && !state->stopped) {
            impl_->bridge->restart(state->resources, state->program.settings);
        }
        state->stopped = stopped;
        if (stopped) {
            continue;
        }
        const auto localTime = std::max(0.0, elapsed - state->program.startTime);
        const auto localDelta = std::min(delta, localTime);
        Fluid2DFrame frame{};
        if (!liberafx::gpu::makeFluid2DFrame(state->program.settings, localDelta, frame)) {
            return error(detail, "Godot rejected a Fluid2D frame delta", Result::InvalidArgument);
        }
        if (frame.substeps == 0) {
            continue;
        }
        if (state->program.settings.pushedBy < 0 && !state->resources.fluidField) {
            impl_->bridge->dispatch(state->resources, state->program.settings, state->plan, frame);
            continue;
        }
        // Pushed by (docs/design/fluid-fields.md section 6): this scope's World Fields as of this frame's advance,
        // and the domain (centred metres) placed in effect space: effect -> world is the coordinate basis
        // (never the owner's transform); the fluid surface is drawTransform scaled.
        auto scope = SpawnableScope{};
        if (state->program.instanceId != 0) {
            scope.kind = SpawnableScopeKind::Instance;
            std::memcpy(scope.containerId, state->program.containerId.data(), 16);
            scope.instanceId = state->program.instanceId;
        }
        const std::uint32_t* words = nullptr;
        auto wordCount = std::size_t{};
        auto bytes = PackedByteArray{};
        const auto fields = state->program.settings.pushedBy >= 0 ? host.worldFieldGpuData(scope, words, wordCount)
            : Result::InvalidHandle;
        if (fields == Result::Ok && wordCount != 0) {
            // #191: the buffer starts at the first frame's size and grows; no frame is dropped.
            if (wordCount > std::numeric_limits<std::uint32_t>::max()) {
                return error(detail, "The World Fields of a fluid exceed Godot's buffer limit", Result::InsufficientWork);
            }
            const auto reserved = impl_->bridge->reserveWorldFields(state->resources, state->plan,
                static_cast<std::uint32_t>(liberafx::world_field_pack::blockWords(words, wordCount)), detail);
            if (reserved != Result::Ok) {
                return reserved;
            }
            if (bytes.resize(static_cast<std::int64_t>(wordCount * 4)) != OK) {
                return error(detail, "Could not stage the Fluid2D World Fields", Result::InsufficientWork);
            }
            std::memcpy(bytes.ptrw(), words, wordCount * 4);
        } else if (fields != Result::Ok && fields != Result::InvalidHandle) {
            return error(detail, "Cannot read the World Fields of a fluid", fields);
        }
        state->resources.worldFieldWords = static_cast<std::uint32_t>(bytes.size() / 4);
        // Relative to O on both sides (effect basis and surface), so nothing far from the origin is rounded.
        const auto surfaceToWorld = state->drawRelative;
        const auto s = static_cast<real_t>(state->program.sizeScale);
        const auto shallow = state->program.settings.model == 2;
        const auto domain = Transform3D(Basis(Vector3(s, 0, 0), shallow ? Vector3(0, 0, s) : Vector3(0, s, 0),
            shallow ? Vector3(0, s, 0) : Vector3(0, 0, s)), Vector3());
        const auto domainToEffect = effectToWorld.affine_inverse() * surfaceToWorld * domain;
        auto columns = std::array<double, 16>{};
        for (auto row = 0; row < 3; ++row) {
            for (auto column = 0; column < 3; ++column) {
                columns[column * 4 + row] = domainToEffect.basis.rows[row][column];
            }
            columns[12 + row] = domainToEffect.origin[row];
        }
        columns[15] = 1;
        state->resources.frame = gpu_detail::fluidGridFrame();
        if (state->resources.fluidField) {
            state->resources.fluidField->placement = gpu_detail::rowMajor(columns);
            state->resources.fluidField->frame.store(state->resources.frame);
        }
        impl_->bridge->dispatch(state->resources, state->program.settings, state->plan, frame, bytes, columns);
    }
    synchronizePresentation();
    return Result::Ok;
}

void PackageFluid2DRenderer::synchronizePresentation(bool exiting)
{
    if (!impl_ || !impl_->server) {
        return;
    }
    auto* scope = impl_->rootNodeId != 0
        ? Object::cast_to<FluidRenderScopeNode>(ObjectDB::get_instance(impl_->rootNodeId))
        : nullptr;
    if (!scope) {
        return;
    }
    auto ownerVisible = !exiting;
    if (!exiting && scope->is_inside_tree()) {
        auto* ancestor = scope->get_parent();
        while (ancestor && !Object::cast_to<Node3D>(ancestor)) {
            if (Object::cast_to<Viewport>(ancestor)) {
                ancestor = nullptr;
                break;
            }
            ancestor = ancestor->get_parent();
        }
        // Only visibility comes from the owner: its transform never places the fluid.
        if (auto* spatialOwner = Object::cast_to<Node3D>(ancestor)) {
            ownerVisible = spatialOwner->is_visible_in_tree();
        }
    }
    for (auto& state : impl_->active) {
        if (!state->drawItem.is_valid()) {
            continue;
        }
        if (exiting || !scope->is_inside_tree()) {
            impl_->server->instance_set_visible(state->drawItem, false);
            impl_->server->instance_set_scenario(state->drawItem, RID{});
            continue;
        }
        const auto world = worldOf(*scope);
        impl_->server->instance_set_scenario(state->drawItem,
            world.is_valid() ? world->get_scenario() : RID{});
        impl_->server->instance_set_transform(state->drawItem, state->drawTransform);
        impl_->server->instance_set_visible(state->drawItem,
            world.is_valid() && ownerVisible && scope->is_visible_in_tree() && !state->stopped);
    }
}

void PackageFluid2DRenderer::costs(std::uint64_t& bytes, std::uint64_t& dropped) const noexcept
{
    bytes += impl_->reservedBytes;
    dropped += impl_->droppedCount;
}

auto PackageFluid2DRenderer::isEmpty() const noexcept -> bool
{
    return !impl_ || (impl_->active.empty() && impl_->templates.empty());
}

auto PackageFluid2DRenderer::outputTexture(const FluidNodeId& node, const FluidNodeId& container,
    GeneratorInstanceId instance, bool fields, bool straight) const -> Ref<Texture2D>
{
    if (!impl_ || !Thread::is_main_thread())
    {
        return {};
    }
    for (const auto& state : impl_->active)
    {
        if (state->program.nodeId == node && state->program.containerId == container &&
            state->program.instanceId == instance)
        {
            return fields ? state->fieldTexture : straight ? state->colorTexture : state->texture;
        }
    }
    return {};
}

auto PackageFluid2DRenderer::fluidFieldSources() const -> std::vector<gpu_detail::FluidFieldSource>
{
    auto sources = std::vector<gpu_detail::FluidFieldSource>{};
    for (const auto& state : impl_->active)
        if (state->resources.fluidField)
            sources.push_back({gpu_detail::fieldSourceId(state->program.containerId, state->program.instanceId, state->program.nodeId),
                state->resources.fluidField, gpu_detail::fieldSourceScope(state->program.containerId, state->program.instanceId),
                state->stopped});
    return sources;
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
void PackageFluid2DRenderer::testFluidFields(Array& out) const
{
    for (const auto& state : impl_->active)
    {
        const auto& field = state->resources.fluidField;
        if (!field) continue;
        auto item = Dictionary{};
        std::lock_guard<std::mutex> guard(field->lock);
        item["kind"] = "Fluid 2D";
        item["tag"] = String::utf8(field->config.tags.front().c_str());
        item["deliveries"] = field->deliveries;
        item["grids"] = field->grids.load();
        item["max_speed"] = field->lastMaxSpeed;
        item["map"] = static_cast<std::int64_t>(state->resources.sourceMap.get_id());
        out.append(item);
    }
}

auto PackageFluid2DRenderer::testReadFields(Dictionary& fields, String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || !impl_ || impl_->active.empty()) {
        return error(detail, "Fluid2D test readback requires an active root field set",
            Result::InvalidArgument);
    }
    const auto& state = *impl_->active.front();
    const auto cells = static_cast<std::uint64_t>(state.program.settings.width) *
        state.program.settings.height;
    auto rawFields = std::array<PackedByteArray, kLbFieldCount>{};
    auto result = impl_->bridge->testReadFields(state.resources, cells * 16, rawFields, detail);
    if (result != Result::Ok) {
        return result;
    }
    const auto names = std::array<const char*, kLbFieldCount>{
        "velocity", "velocityScratch", "dye", "dyeScratch", "divergence", "pressure",
        "pressureScratch"};
    fields["width"] = static_cast<std::int64_t>(state.program.settings.width);
    fields["height"] = static_cast<std::int64_t>(state.program.settings.height);
    fields["pressureIterations"] =
        static_cast<std::int64_t>(state.program.settings.pressureIterations);
    // #191: the newest frame's World Field words and the buffer holding them (none without pushing Fields).
    fields["world_field_words"] = static_cast<std::int64_t>(state.resources.worldFieldWords);
    fields["world_field_capacity"] = static_cast<std::int64_t>(state.resources.worldFieldCapacity);
    for (auto index = std::size_t{}; index < kLbFieldCount; ++index) {
        auto values = PackedFloat32Array{};
        const auto floatCount = rawFields[index].size() / static_cast<std::int64_t>(sizeof(float));
        if (values.resize(floatCount) != OK) {
            return error(detail, "Could not allocate Fluid2D test field values",
                Result::InsufficientWork);
        }
        std::memcpy(values.ptrw(), rawFields[index].ptr(), static_cast<std::size_t>(rawFields[index].size()));
        fields[names[index]] = values;
    }
    return Result::Ok;
}

auto PackageFluid2DRenderer::testDisableSourceAndZeroForces(String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || !impl_ || impl_->active.empty()) {
        return error(detail, "Fluid2D test source setup requires an active root field set",
            Result::InvalidArgument);
    }
    auto& state = *impl_->active.front();
    const auto cells = static_cast<std::uint64_t>(state.program.settings.width) *
        state.program.settings.height;
    const auto result = impl_->bridge->testZeroVelocity(state.resources, cells * 16, detail);
    if (result != Result::Ok) {
        return result;
    }
    state.program.settings.sourceEnabled = false;
    state.program.settings.sourceVelocityX = 0;
    state.program.settings.sourceVelocityY = 0;
    state.program.settings.buoyancy = 0;
    return Result::Ok;
}

auto PackageFluid2DRenderer::testSetPressureIterations(std::uint32_t iterations,
    String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || !impl_ || impl_->active.empty() ||
        iterations < 1 || iterations > 128) {
        return error(detail, "Fluid2D test pressure iteration count is invalid",
            Result::InvalidArgument);
    }
    auto& state = *impl_->active.front();
    auto settings = state.program.settings;
    settings.pressureIterations = iterations;
    auto plan = Fluid2DPlan{};
    if (!liberafx::gpu::makeFluid2DPlan(settings, plan)) {
        return error(detail, "Could not create the Fluid2D test pressure plan",
            Result::InvalidArgument);
    }
    const auto result = impl_->bridge->testRebuildUniformSets(state.resources, plan, detail);
    if (result != Result::Ok) {
        return result;
    }
    state.program.settings = settings;
    state.plan = plan;
    return Result::Ok;
}

auto PackageFluid2DRenderer::testSetDrawMatrix(const PackedFloat64Array& values,
    String& detail) -> Result
{
    detail = String{};
    if (!Thread::is_main_thread() || !impl_ || impl_->active.empty() || values.size() != 16) {
        return error(detail, "Fluid2D test Draw Matrix requires 16 values and an active root field set",
            Result::InvalidArgument);
    }
    auto matrix = std::array<std::array<double, 4>, 4>{};
    for (auto index = 0; index < values.size(); ++index) {
        matrix[static_cast<std::size_t>(index / 4)][static_cast<std::size_t>(index % 4)] =
            values[index];
    }
    auto transform = Transform3D{};
    const auto result = transformFromRows(matrix, transform, detail);
    if (result != Result::Ok) {
        return result;
    }
    impl_->active.front()->drawTransform = transform;
    impl_->active.front()->drawRelative = transform;
    synchronizePresentation();
    return Result::Ok;
}
#endif

}

