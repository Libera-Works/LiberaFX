#include "LiberaFxGodotDevelopment.h"
#include "LiberaFxGodotAssetOverride.h"
#include "LiberaFxGodotDebugPlayback.h"
#include "LiberaFxGodotEditor.h"
#include "LiberaFxGodotLiveGame.h"

#include <godot_cpp/classes/engine.hpp>

namespace liberafx::godot_adapter {

void registerDevelopmentClasses()
{
    godot::ClassDB::register_class<LiberaFxDebugPlayer>();
    godot::ClassDB::register_class<LiberaLiveGameEndpoint>();
    registerAssetOverrideClasses();
    registerPreviewConnection();
}

auto inEditor() -> bool
{
    return godot::Engine::get_singleton()->is_editor_hint();
}

void sceneChangedInEditor()
{
    auto* engine = godot::Engine::get_singleton();
    if (engine->has_singleton("EditorInterface")) engine->get_singleton("EditorInterface")->call("mark_scene_as_unsaved");
}

} // namespace liberafx::godot_adapter
