// What the editor's inspector and scene files see of LiberaLiveGameEndpoint. It is in both libraries.
#include "LiberaFxGodotLiveGame.h"

#include <godot_cpp/core/class_db.hpp>

namespace liberafx::godot_adapter {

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

} // namespace liberafx::godot_adapter
