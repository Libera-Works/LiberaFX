#include "Modules/ModuleManager.h"

void LiberaStartAssetOverrideMarker(); // LiberaAssetOverride.cpp (#141; no-op in shipping builds)
void LiberaStopAssetOverrideMarker();

class FLiberaRuntimeForUnrealModule final : public IModuleInterface
{
public:
    bool SupportsDynamicReloading() override { return false; }
    void StartupModule() override { LiberaStartAssetOverrideMarker(); }
    void ShutdownModule() override { LiberaStopAssetOverrideMarker(); }
};

IMPLEMENT_MODULE(FLiberaRuntimeForUnrealModule, LiberaRuntimeForUnreal)
