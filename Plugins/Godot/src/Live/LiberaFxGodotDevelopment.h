#pragma once
// The parts for development only (docs/design/foundation-2.md 2.6). LiberaFxGodotDevelopment.cpp fills them in the library of the
// editor and of debug templates, LiberaFxGodotNoDevelopment.cpp in the library of finished games.

namespace liberafx::godot_adapter {

// LiberaFxDebugPlayer, LiberaLiveGameEndpoint, the marker of asset overrides (#141) and LiberaPreviewConnection (#237).
void registerDevelopmentClasses();
void registerPreviewConnection(); // LiberaFxGodotPreviewConnection.cpp

} // namespace liberafx::godot_adapter
