// Live Game on Godot (#139): the isolated local spool endpoint as a node. Core's host::LiveGameSession and
// host::LiveGameEndpoint keep slots, requests, completions and the protocol; this file only makes, ends and counts
// playbacks (a Node3D holder with a LiberaEffectPlayer child each) and answers the asset check of #141 transfers.
#include "LiberaFxGodotLiveGame.h"
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotAssetOverride.h"
#include "liberafx/engine/Live/LbLiveGame.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <memory>
#include <string>

namespace liberafx::godot_adapter {
namespace {

auto utf8(const godot::String& text) -> std::string
{
    const auto bytes = text.utf8();
    return std::string(bytes.get_data(), static_cast<std::size_t>(bytes.length()));
}

// Nodes are looked up by id each time: the scene may free them before the session does.
class GodotPlayback final : public host::LiveGamePlayback {
public:
    std::uint64_t holderId = 0, playerId = 0;
    auto holder() const -> godot::Node3D*
    { return godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(holderId)); }
    auto player() const -> LiberaEffectPlayer*
    { return godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(playerId)); }
    ~GodotPlayback() override
    {
        if (auto* live = player()) live->stop();
        if (auto* node = holder()) node->queue_free();
    }
    auto finish(double seconds) -> Result override
    {
        auto* live = player();
        return live ? static_cast<Result>(live->finish(seconds)) : Result::InvalidHandle;
    }
    auto finished() const -> bool override
    {
        auto* live = player();
        return !live || !live->is_playing();
    }
    auto renderCount() const -> std::uint32_t override
    {
        auto* player = this->player();
        if (!player) return 0;
        const auto count = static_cast<std::int64_t>(player->get_render_stats().get("render_server_instances", 0));
        return count > 0 ? static_cast<std::uint32_t>(count) : 0u;
    }
    void clearDebugDraw() override {} // Godot playbacks keep no preview debug draw
};

} // namespace

class LiberaLiveGameEndpoint::Engine final : public host::LiveGameEngine {
public:
    explicit Engine(LiberaLiveGameEndpoint& owner) : owner_(owner) {}
    auto ready() const -> bool override { return owner_.is_inside_tree(); }
    // #141: an asset transfer is refused when the game cannot resolve an engine asset it references. Core calls
    // this from pump (the main thread).
    auto hasAsset(host::EngineAssetKind kind, std::string_view identity) -> bool override
    {
        return gameHasAsset(kind, identity, owner_.resourceBindings_, &owner_);
    }
    auto create(const std::uint8_t* bytes, std::size_t count, bool, std::unique_ptr<host::LiveGamePlayback>& out,
        std::string& error) -> Result override
    {
        auto playback = std::make_unique<GodotPlayback>();
        auto* holder = memnew(godot::Node3D);
        holder->set_name("LiberaFxLive");
        holder->set_visible(false); // shown at commit
        owner_.add_child(holder);
        auto* player = memnew(LiberaEffectPlayer);
        holder->add_child(player);
        playback->holderId = holder->get_instance_id();
        playback->playerId = player->get_instance_id();
        owner_.applyBindings(*player);
        auto package = PackedByteArray{};
        package.resize(static_cast<std::int64_t>(count));
        std::copy(bytes, bytes + count, package.ptrw());
        const auto result = static_cast<Result>(player->play(package, -1.0));
        if (result != Result::Ok) {
            error = utf8(player->get_gpu_error());
            return result;
        }
        out = std::move(playback);
        return Result::Ok;
    }
    void commit(host::LiveGamePlayback& playback) override
    {
        if (auto* holder = static_cast<GodotPlayback&>(playback).holder()) holder->set_visible(true);
    }

private:
    LiberaLiveGameEndpoint& owner_;
};

LiberaLiveGameEndpoint::LiberaLiveGameEndpoint() = default;
LiberaLiveGameEndpoint::~LiberaLiveGameEndpoint() { stop_endpoint(); }

void LiberaLiveGameEndpoint::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_development_opt_in", "enabled"), &LiberaLiveGameEndpoint::set_development_opt_in);
    ClassDB::bind_method(D_METHOD("get_development_opt_in"), &LiberaLiveGameEndpoint::get_development_opt_in);
    ClassDB::bind_method(D_METHOD("set_isolated_session_root", "path"), &LiberaLiveGameEndpoint::set_isolated_session_root);
    ClassDB::bind_method(D_METHOD("get_isolated_session_root"), &LiberaLiveGameEndpoint::get_isolated_session_root);
    ClassDB::bind_method(D_METHOD("set_resource_bindings", "bindings"), &LiberaLiveGameEndpoint::set_resource_bindings);
    ClassDB::bind_method(D_METHOD("get_resource_bindings"), &LiberaLiveGameEndpoint::get_resource_bindings);
    ClassDB::bind_method(D_METHOD("start_endpoint"), &LiberaLiveGameEndpoint::start_endpoint);
    ClassDB::bind_method(D_METHOD("pump_endpoint"), &LiberaLiveGameEndpoint::pump_endpoint);
    ClassDB::bind_method(D_METHOD("stop_endpoint"), &LiberaLiveGameEndpoint::stop_endpoint);
    ClassDB::bind_method(D_METHOD("get_endpoint_directory"), &LiberaLiveGameEndpoint::get_endpoint_directory);
    ClassDB::bind_method(D_METHOD("get_last_error"), &LiberaLiveGameEndpoint::get_last_error);
    ClassDB::bind_method(D_METHOD("list_instances"), &LiberaLiveGameEndpoint::list_instances);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "development_opt_in"), "set_development_opt_in",
        "get_development_opt_in");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::STRING, "isolated_session_root", godot::PROPERTY_HINT_GLOBAL_DIR),
        "set_isolated_session_root", "get_isolated_session_root");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::DICTIONARY, "resource_bindings"), "set_resource_bindings",
        "get_resource_bindings");
}

void LiberaLiveGameEndpoint::_ready()
{
    if (godot::OS::get_singleton()->has_feature("editor_hint")) return; // not inside the editor itself
    set_process(true);
    start_endpoint();
}

void LiberaLiveGameEndpoint::_process(double)
{
    pump_endpoint();
}

void LiberaLiveGameEndpoint::_exit_tree()
{
    stop_endpoint();
}

bool LiberaLiveGameEndpoint::start_endpoint()
{
    if (session_) return true;
    if (!developmentOptIn_) return false;
    if (!godot::OS::get_singleton()->is_debug_build()) {
        lastError_ = "Live Game endpoints run only in debug builds.";
        return false;
    }
    if (!is_inside_tree()) {
        lastError_ = "Add the endpoint to the scene tree first.";
        return false;
    }
    session_ = host::LiveGameSession::create();
    engine_ = std::make_unique<Engine>(*this);
    endpoint_ = std::make_unique<host::LiveGameEndpoint>();
    const auto opened = endpoint_->open(utf8(isolatedSessionRoot_), "Godot", *session_,
        static_cast<std::uint32_t>(godot::OS::get_singleton()->get_process_id()));
    if (opened != Result::Ok) {
        lastError_ = godot::String::utf8(endpoint_->lastError().c_str());
        stop_endpoint();
        return false;
    }
    endpointDirectory_ = godot::String::utf8(endpoint_->directory().c_str());
    lastError_ = "";
    LiberaAssetOverrideMarker::ensure(*this); // #141: shows while transferred assets are in force
    return true;
}

void LiberaLiveGameEndpoint::pump_endpoint()
{
    if (!session_ || !endpoint_) return;
    endpoint_->pump(*engine_);
    lastError_ = godot::String::utf8(endpoint_->lastError().c_str());
}

void LiberaLiveGameEndpoint::stop_endpoint()
{
    if (endpoint_) endpoint_->close();
    if (session_) session_->shutdown();
    endpoint_.reset();
    session_.reset();
    engine_.reset();
}

godot::Array LiberaLiveGameEndpoint::list_instances() const
{
    auto result = godot::Array{};
    if (!session_) return result;
    for (const auto& live : session_->list()) {
        auto item = godot::Dictionary{};
        item["target"] = godot::String::utf8(host::liveGameTarget(live.id).c_str());
        item["label"] = godot::String::utf8(live.label.c_str());
        item["finished"] = live.finished;
        item["render_count"] = static_cast<std::int64_t>(live.renderCount);
        auto* playback = static_cast<GodotPlayback*>(session_->find(live.id));
        item["player"] = playback ? static_cast<godot::Object*>(playback->player()) : nullptr;
        result.push_back(item);
    }
    return result;
}

void LiberaLiveGameEndpoint::applyBindings(LiberaEffectPlayer& player) const
{
    const auto keys = resourceBindings_.keys();
    for (auto index = std::int64_t{}; index < keys.size(); ++index) {
        const auto key = godot::String(keys[index]);
        const auto value = resourceBindings_[keys[index]];
        if (auto mesh = godot::Ref<godot::Mesh>(value); mesh.is_valid()) player.set_mesh_binding(key, mesh);
        else if (auto texture = godot::Ref<godot::Texture2D>(value); texture.is_valid()) player.set_texture_binding(key, texture);
        else if (auto material = godot::Ref<godot::Material>(value); material.is_valid())
            player.set_material_binding(key, material);
    }
}

void registerLiveGameClasses()
{
    godot::ClassDB::register_class<LiberaLiveGameEndpoint>();
    registerAssetOverrideClasses();
}

} // namespace liberafx::godot_adapter
