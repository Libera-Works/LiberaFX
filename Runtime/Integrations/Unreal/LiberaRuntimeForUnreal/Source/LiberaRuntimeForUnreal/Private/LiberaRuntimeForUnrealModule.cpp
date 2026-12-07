#include "Modules/ModuleManager.h"

class FLiberaRuntimeForUnrealModule final : public IModuleInterface
{
public:
    bool SupportsDynamicReloading() override { return false; }
};

IMPLEMENT_MODULE(FLiberaRuntimeForUnrealModule, LiberaRuntimeForUnreal)
