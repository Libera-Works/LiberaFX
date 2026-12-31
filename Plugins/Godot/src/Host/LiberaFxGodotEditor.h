#pragma once
// What the runtime asks the Godot editor (docs/design/foundation-2.md 2.6). The library of the editor and of debug templates answers
// in Live/LiberaFxGodotDevelopment.cpp, the library of finished games in Live/LiberaFxGodotNoDevelopment.cpp.

namespace liberafx::godot_adapter {

// True: the scene is open in the editor and no game runs.
auto inEditor() -> bool;
// A node was added to the scene that the editor shows: it has to be saved.
void sceneChangedInEditor();

} // namespace liberafx::godot_adapter
