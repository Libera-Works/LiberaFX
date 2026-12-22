// #300 the shared texture of material parameter values (LiberaFxGodotMaterialParameters.h).
#include "LiberaFxGodotMaterialParameters.h"
#include "LiberaFxGodotSharedMaterials.h"
#include "../Gpu/LiberaFxGodotGpuMaterialParameters.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>

namespace liberafx::godot_adapter::material_parameters {
namespace {

constexpr auto kLbReleaseFrames = std::uint64_t{4};
constexpr auto kLbCompatibilityRows = std::uint32_t{4096}; // GLES 3 devices take 4096 texels a side or more

struct FreedRange final { std::uint32_t first = 0, count = 0; std::uint64_t frame = 0; };

struct Store final {
    std::mutex lock; // a range may be let go on the render thread
    std::map<std::uint32_t, std::uint32_t> open; // free texels: first, count
    std::vector<FreedRange> freed;
    std::uint32_t ranges = 0, texels = 0;
    std::uint64_t frame = 0;
    // Main thread.
    std::uint32_t rows = 0;
    godot::Ref<godot::Texture2DRD> deviceTexture;   // Forward+ and Mobile: written by compute passes
    godot::Ref<godot::ImageTexture> noValues;       // one texel: the uniform while nothing has values (GLES 3 needs a texture)
    godot::Ref<godot::ImageTexture> imageTexture;   // Compatibility: uploaded whole once a frame
    godot::PackedByteArray image;
    bool fromSetting = false; // Godot made the uniform itself, from the project setting
    bool dirty = false, registered = false, following = false, full = false;
};

auto store() -> Store&
{
    static auto value = Store{};
    return value;
}

auto uniformName() -> godot::StringName { return godot::StringName("libera_parameter_values"); }

auto device() -> godot::RenderingDevice*
{
    auto* server = godot::RenderingServer::get_singleton();
    return server ? server->get_rendering_device() : nullptr;
}

void addOpen(Store& state, std::uint32_t first, std::uint32_t count)
{
    auto next = state.open.lower_bound(first);
    if (next != state.open.begin())
    {
        const auto before = std::prev(next);
        if (before->first + before->second == first)
        {
            first = before->first;
            count += before->second;
            state.open.erase(before);
        }
    }
    if (next != state.open.end() && first + count == next->first)
    {
        count += next->second;
        state.open.erase(next);
    }
    state.open[first] = count;
}

// Every frame while there are ranges, before Godot draws: freed ranges come back, and Compatibility uploads its image.
void beforeDraw()
{
    auto& state = store();
    auto empty = false;
    {
        std::lock_guard<std::mutex> guard(state.lock);
        ++state.frame;
        const auto due = [&state](const FreedRange& range) { return state.frame - range.frame >= kLbReleaseFrames; };
        for (const auto& range : state.freed)
            if (due(range)) addOpen(state, range.first, range.count);
        state.freed.erase(std::remove_if(state.freed.begin(), state.freed.end(), due), state.freed.end());
        empty = state.ranges == 0 && state.freed.empty();
        if (empty) state.open.clear();
    }
    auto* server = godot::RenderingServer::get_singleton();
    if (empty)
    {
        // Nothing uses it any more: the texture goes, and every instance uniform left reads defaults.
        server->global_shader_parameter_set(uniformName(), state.noValues->get_rid());
        if (state.deviceTexture.is_valid()) state.deviceTexture->set_texture_rd_rid(godot::RID{});
        state.deviceTexture.unref();
        state.imageTexture.unref();
        state.image = {};
        state.rows = 0;
        state.dirty = state.full = false;
        gpu_detail::releaseParameterStore();
        server->disconnect("frame_pre_draw", callable_mp_static(&beforeDraw));
        state.following = false;
        return;
    }
    if (!state.dirty || state.imageTexture.is_null()) return;
    state.dirty = false;
    state.imageTexture->update(godot::Image::create_from_data(static_cast<int>(kLbTextureWidth), static_cast<int>(state.rows),
        false, godot::Image::FORMAT_RGBAF, state.image));
}

// Main thread: a texture of more rows with the old values, then the global uniform to it.
auto grow(Store& state, std::uint32_t rows) -> bool
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return false;
    if (auto* renderingDevice = device())
    {
        if (rows > static_cast<std::uint64_t>(renderingDevice->limit_get(godot::RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D))) return false;
        const auto image = gpu_detail::growParameterTexture(rows);
        if (!image.is_valid()) return false;
        if (state.deviceTexture.is_null()) state.deviceTexture.instantiate();
        state.deviceTexture->set_texture_rd_rid(image);
        gpu_detail::releaseOldParameterTexture();
        server->global_shader_parameter_set(uniformName(), state.deviceTexture->get_rid());
    }
    else
    {
        if (rows > kLbCompatibilityRows) return false;
        const auto before = state.image.size();
        const auto bytes = static_cast<std::int64_t>(rows) * kLbTextureWidth * 16;
        if (state.image.resize(bytes) != godot::OK) return false;
        std::memset(state.image.ptrw() + before, 0, static_cast<std::size_t>(bytes - before));
        const auto image = godot::Image::create_from_data(static_cast<int>(kLbTextureWidth), static_cast<int>(rows), false,
            godot::Image::FORMAT_RGBAF, state.image);
        state.imageTexture = godot::ImageTexture::create_from_image(image);
        if (state.imageTexture.is_null()) return false;
        server->global_shader_parameter_set(uniformName(), state.imageTexture->get_rid());
    }
    std::lock_guard<std::mutex> guard(state.lock);
    addOpen(state, state.rows * kLbTextureWidth, (rows - state.rows) * kLbTextureWidth);
    state.rows = rows;
    return true;
}

auto take(Store& state, std::uint32_t count) -> std::shared_ptr<const Range>
{
    std::lock_guard<std::mutex> guard(state.lock);
    for (auto item = state.open.begin(); item != state.open.end(); ++item)
    {
        if (item->second < count) continue;
        const auto first = item->first, left = item->second - count;
        state.open.erase(item);
        if (left != 0) state.open[first + count] = left;
        ++state.ranges;
        state.texels += count;
        return std::make_shared<const Range>(first, count);
    }
    return nullptr;
}

auto allocate(std::uint64_t count) -> std::shared_ptr<const Range>
{
    auto& state = store();
    if (count == 0 || count > 0x7fffffffull) return nullptr;
    if (!state.following)
    {
        initialize();
        auto* server = godot::RenderingServer::get_singleton();
        if (!server || server->connect("frame_pre_draw", callable_mp_static(&beforeDraw)) != godot::OK) return nullptr;
        state.following = true;
    }
    if (auto range = take(state, static_cast<std::uint32_t>(count))) return range;
    const auto needed = state.rows + (count + kLbTextureWidth - 1) / kLbTextureWidth;
    auto rows = std::uint64_t{std::max(state.rows, 4u)};
    while (rows < needed) rows *= 2;
    if (rows <= 0xffffu * 4u && (grow(state, static_cast<std::uint32_t>(rows)) || grow(state, static_cast<std::uint32_t>(needed))))
        return take(state, static_cast<std::uint32_t>(count));
    if (!state.full)
        godot::UtilityFunctions::push_warning("LiberaFX: the material parameter values need a larger texture than this device "
            "has; the draws past it show the parameters' defaults.");
    state.full = true;
    return nullptr;
}

} // namespace

Range::~Range()
{
    auto& state = store();
    std::lock_guard<std::mutex> guard(state.lock);
    --state.ranges;
    state.texels -= count_;
    state.freed.push_back({first_, count_, state.frame});
}

auto Values::reserve(std::uint32_t instances) -> bool
{
    const auto texels = layout_->texels();
    if (texels == 0 || (range_ && instances <= capacity_)) return true;
    auto capacity = std::uint32_t{16};
    while (capacity < instances) capacity *= 2;
    // The old range stays this draw's until the new one is there; nothing in it is needed again.
    auto range = allocate(std::uint64_t{capacity} * texels);
    if (!range) range = allocate(std::uint64_t{instances} * texels), capacity = instances;
    range_ = std::move(range);
    capacity_ = range_ ? capacity : 0;
    return range_ != nullptr;
}

void Values::place(const godot::RID& instance, std::uint32_t firstMember)
{
    if (!instance.is_valid()) return;
    const auto& layout = *layout_;
    // As LiberaParameterAt reads it (Editor/Services/Materials/MaterialParameterFiles.Godot.cs).
    const auto value = range_ ? godot::Vector4i(static_cast<std::int32_t>(range_->first() + firstMember * layout.texels() + 1),
        static_cast<std::int32_t>(layout.texels()), layout.sprite ? static_cast<std::int32_t>(1u + 256u * kLbSpriteBlocks) : 0,
        static_cast<std::int32_t>(layout.parameters.firstChannel / 4)) : godot::Vector4i(-1, 0, 0, 0);
    const auto known = std::find_if(placed_.begin(), placed_.end(), [&](const auto& entry) { return entry.first == instance; });
    if (known != placed_.end() && known->second == value) return;
    if (known != placed_.end()) known->second = value;
    else placed_.emplace_back(instance, value);
    godot::RenderingServer::get_singleton()->instance_geometry_set_shader_parameter(instance, "libera_parameter_place", value);
}

auto Values::begin(std::uint32_t instances) -> float*
{
    if (layout_->texels() == 0 || !reserve(instances)) return nullptr;
    const auto bytes = static_cast<std::int64_t>(instances) * layout_->texels() * 16;
    if (bytes_.size() != bytes && bytes_.resize(bytes) != godot::OK) return nullptr;
    return reinterpret_cast<float*>(bytes_.ptrw());
}

void Values::upload()
{
    if (!range_ || bytes_.is_empty()) return;
    auto& state = store();
    if (device())
    {
        gpu_detail::uploadParameterValues(range_->first(), bytes_);
        return;
    }
    const auto offset = static_cast<std::int64_t>(range_->first()) * 16;
    if (offset + bytes_.size() > state.image.size()) return;
    std::memcpy(state.image.ptrw() + offset, bytes_.ptr(), static_cast<std::size_t>(bytes_.size()));
    state.dirty = true;
}

auto make(bool reads, bool sprite, const draw::MaterialParameters& parameters) -> std::unique_ptr<Values>
{
    if (!reads) return nullptr;
    auto layout = Layout{};
    layout.parameters = parameters;
    layout.sprite = sprite;
    return std::make_unique<Values>(std::move(layout));
}

auto sharedSpriteMaterial(const sprites::MaterialChoice& choice, int priority) -> godot::Ref<godot::ShaderMaterial>
{
    const auto source = godot::Ref<godot::ShaderMaterial>(godot::Object::cast_to<godot::ShaderMaterial>(choice.engine.ptr()));
    if (choice.kind != sprites::MaterialKind::Engine || source.is_null() || !reads(choice.engine) || readsDrawTextures(source))
        return {};
    if (choice.parameters.empty() && (priority == 0 || source->get_render_priority() == priority)) return source;
    auto key = godot::Array{};
    key.append("sprite");
    key.append(priority);
    shared_materials::appendState(key, source);
    for (const auto& [name, value] : choice.parameters)
    {
        key.append(name);
        if (value.get_type() == godot::Variant::OBJECT) key.append(shared_materials::id(godot::Ref<godot::Resource>(value)));
        else key.append(value);
    }
    if (const auto found = godot::Ref<godot::ShaderMaterial>(shared_materials::find(key)); found.is_valid()) return found;
    const auto copy = godot::Ref<godot::ShaderMaterial>(source->duplicate());
    if (copy.is_null()) return {};
    for (const auto& [name, value] : choice.parameters) copy->set_shader_parameter(name, value);
    if (priority != 0) copy->set_render_priority(priority);
    shared_materials::store(key, copy);
    return copy;
}

void initialize()
{
    auto& state = store();
    if (state.registered) return;
    if (!godot::Engine::get_singleton()->has_singleton("RenderingServer"))
    {
        // As the game starts, before the server: Godot makes the uniform from this setting before it loads a scene, whose
        // shaders need it. The setting equals its initial value, so it is never saved into the project.
        auto* settings = godot::ProjectSettings::get_singleton();
        const auto setting = godot::String("shader_globals/") + godot::String(uniformName());
        auto value = godot::Dictionary{};
        value["type"] = "sampler2D";
        value["value"] = "";
        if (!settings->has_setting(setting)) settings->set_setting(setting, value);
        settings->set_initial_value(setting, value);
        state.fromSetting = true;
        return;
    }
    auto* server = godot::RenderingServer::get_singleton();
    state.noValues = godot::ImageTexture::create_from_image(godot::Image::create_empty(1, 1, false, godot::Image::FORMAT_RGBAF));
    if (state.noValues.is_null()) return;
    const auto texture = state.noValues->get_rid();
    if (state.fromSetting) server->global_shader_parameter_set(uniformName(), texture);
    else server->global_shader_parameter_add(uniformName(), godot::RenderingServer::GLOBAL_VAR_TYPE_SAMPLER2D, texture);
    state.registered = true;
}

void release()
{
    auto& state = store();
    if (!state.registered) return;
    state.registered = state.fromSetting = false;
    // At the game's end Godot has already cleared the global uniforms and taken the server from the extensions.
    auto* server = godot::Engine::get_singleton()->has_singleton("RenderingServer") ? godot::RenderingServer::get_singleton() : nullptr;
    if (server)
    {
        if (state.following) server->disconnect("frame_pre_draw", callable_mp_static(&beforeDraw));
        server->global_shader_parameter_remove(uniformName());
    }
    state.following = false;
    if (state.deviceTexture.is_valid() && server) state.deviceTexture->set_texture_rd_rid(godot::RID{});
    state.noValues.unref();
    state.deviceTexture.unref();
    state.imageTexture.unref();
    state.image = {};
    state.rows = 0;
    if (server) gpu_detail::releaseParameterStore();
}

auto usage() -> Usage
{
    auto& state = store();
    std::lock_guard<std::mutex> guard(state.lock);
    return {state.ranges, state.texels, state.rows};
}

} // namespace liberafx::godot_adapter::material_parameters
