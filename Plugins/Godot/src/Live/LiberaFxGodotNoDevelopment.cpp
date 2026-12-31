// The library of finished games (release templates): it has no code that talks with an editor, no debug player and no live game
// (#574). liberafx_live_preview.gd says so.
#include "LiberaFxGodotDevelopment.h"
#include "LiberaFxGodotAssetOverride.h"
#include "LiberaFxGodotEditor.h"
#include "LiberaFxGodotLiveGame.h"

#include <godot_cpp/core/class_db.hpp>

namespace liberafx::godot_adapter {

void registerDevelopmentClasses()
{
    godot::ClassDB::register_class<LiberaLiveGameEndpoint>(); // a scene with the node loads
}

auto inEditor() -> bool { return false; }
void sceneChangedInEditor() {}

// #141: an asset plays its own package.
auto playedPackage(const godot::PackedByteArray& own) -> PlayedPackage
{
    return {own.ptr(), static_cast<std::size_t>(own.size()), nullptr};
}
void bindTransferredResources(LiberaFxEffect&, const PlayedPackage&) {}
void LiberaAssetOverrideMarker::ensure(godot::Node&) {}

struct LiberaLiveGameEndpoint::Running {};
LiberaLiveGameEndpoint::LiberaLiveGameEndpoint() = default;
LiberaLiveGameEndpoint::~LiberaLiveGameEndpoint() = default;
void LiberaLiveGameEndpoint::_ready() {}
void LiberaLiveGameEndpoint::_process(double) {}
void LiberaLiveGameEndpoint::_exit_tree() {}
bool LiberaLiveGameEndpoint::start_endpoint()
{
    if (developmentOptIn_) lastError_ = "Live Game endpoints run only in debug builds.";
    return false;
}
void LiberaLiveGameEndpoint::pump_endpoint() {}
void LiberaLiveGameEndpoint::stop_endpoint() {}
godot::Array LiberaLiveGameEndpoint::list_instances() const { return {}; }

} // namespace liberafx::godot_adapter
