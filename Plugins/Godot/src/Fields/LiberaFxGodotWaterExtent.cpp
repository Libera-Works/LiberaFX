#include "LiberaFxGodotWaterExtent.h"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <algorithm>
#include <mutex>

namespace liberafx::godot_adapter::water_extent {
namespace {
struct State final {
    std::mutex lock;
    godot::Ref<godot::ImageTexture> none; // one texel without water
    godot::Ref<godot::Texture2DRD> shared;
    godot::RID image;           // the picture of the RenderingDevice
    godot::Vector2i size, wanted;
    bool asked = false;         // the main thread will make it larger
    bool filled = false;        // render thread
    bool fromSetting = false, registered = false;
};

auto state() -> State&
{
    static auto value = State{};
    return value;
}

auto uniformName() -> godot::StringName { return godot::StringName("libera_water_extent"); }

auto server() -> godot::RenderingServer*
{
    return godot::Engine::get_singleton()->has_singleton("RenderingServer") ? godot::RenderingServer::get_singleton() : nullptr;
}

// Main thread.
void grow()
{
    auto& own = state();
    auto* rendering = server();
    auto* device = rendering ? rendering->get_rendering_device() : nullptr;
    auto size = godot::Vector2i{};
    {
        std::lock_guard<std::mutex> guard(own.lock);
        own.asked = false;
        size = own.wanted;
    }
    if (!device || !own.registered || size.x < 1 || size.y < 1) return; // the last water may be gone since
    auto format = godot::Ref<godot::RDTextureFormat>{};
    format.instantiate();
    format->set_format(godot::RenderingDevice::DATA_FORMAT_R32G32_SFLOAT);
    format->set_width(static_cast<std::uint32_t>(size.x));
    format->set_height(static_cast<std::uint32_t>(size.y));
    format->set_usage_bits(godot::RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | godot::RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT |
        godot::RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
    auto view = godot::Ref<godot::RDTextureView>{};
    view.instantiate();
    const auto image = device->texture_create(format, view);
    if (!image.is_valid()) return;
    device->texture_clear(image, godot::Color(kLbNoWater, kLbNoWater, 0, 0), 0, 1, 0, 1);
    if (own.shared.is_null()) own.shared.instantiate();
    own.shared->set_texture_rd_rid(image);
    rendering->global_shader_parameter_set(uniformName(), own.shared->get_rid());
    auto old = image;
    {
        std::lock_guard<std::mutex> guard(own.lock);
        std::swap(old, own.image);
        own.size = size;
    }
    if (old.is_valid()) device->free_rid(old);
}
} // namespace

void initialize()
{
    auto& own = state();
    if (own.registered) return;
    auto* rendering = server();
    if (!rendering)
    {
        // As the game starts, before the server: see material_parameters::initialize.
        auto* settings = godot::ProjectSettings::get_singleton();
        const auto setting = godot::String("shader_globals/") + godot::String(uniformName());
        auto value = godot::Dictionary{};
        value["type"] = "sampler2D";
        value["value"] = "";
        if (!settings->has_setting(setting)) settings->set_setting(setting, value);
        settings->set_initial_value(setting, value);
        own.fromSetting = true;
        return;
    }
    const auto image = godot::Image::create_empty(1, 1, false, godot::Image::FORMAT_RGF);
    image->fill(godot::Color(kLbNoWater, kLbNoWater, 0, 0));
    own.none = godot::ImageTexture::create_from_image(image);
    if (own.none.is_null()) return;
    if (own.fromSetting) rendering->global_shader_parameter_set(uniformName(), own.none->get_rid());
    else rendering->global_shader_parameter_add(uniformName(), godot::RenderingServer::GLOBAL_VAR_TYPE_SAMPLER2D, own.none->get_rid());
    own.registered = true;
}

void release()
{
    auto& own = state();
    if (!own.registered) return;
    own.registered = own.fromSetting = false;
    if (auto* rendering = server()) // else Godot has cleared the global uniforms at the end of the game
    {
        rendering->global_shader_parameter_remove(uniformName());
        if (own.shared.is_valid()) own.shared->set_texture_rd_rid(godot::RID{});
        if (auto* device = rendering->get_rendering_device(); device && own.image.is_valid()) device->free_rid(own.image);
    }
    own.none.unref();
    own.shared.unref();
    own.image = godot::RID{};
    own.size = own.wanted = godot::Vector2i{};
    own.filled = false;
}

void none()
{
    auto& own = state();
    auto old = godot::RID{};
    {
        std::lock_guard<std::mutex> guard(own.lock);
        std::swap(old, own.image);
        own.size = own.wanted = godot::Vector2i{};
    }
    if (!old.is_valid() || !own.registered) return;
    auto* rendering = server();
    if (!rendering) return;
    rendering->global_shader_parameter_set(uniformName(), own.none->get_rid());
    own.shared->set_texture_rd_rid(godot::RID{});
    if (auto* device = rendering->get_rendering_device()) device->free_rid(old);
}

auto current() -> godot::RID
{
    auto& own = state();
    std::lock_guard<std::mutex> guard(own.lock);
    return own.image;
}

auto texture(godot::Vector2i size) -> godot::RID
{
    auto& own = state();
    std::lock_guard<std::mutex> guard(own.lock);
    if (own.image.is_valid() && own.size.x >= size.x && own.size.y >= size.y) return own.image;
    own.wanted = godot::Vector2i(std::max(own.size.x, size.x), std::max(own.size.y, size.y));
    if (!own.asked) callable_mp_static(&grow).call_deferred();
    own.asked = true;
    return godot::RID{};
}

void written(bool value) { state().filled = value; }
auto isWritten() -> bool { return state().filled; }
} // namespace liberafx::godot_adapter::water_extent
