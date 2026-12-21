#include "Modules/ModuleManager.h"

class FLiberaRuntimeCoreModule final : public IModuleInterface
{
public:
    bool SupportsDynamicReloading() override { return false; }
};

IMPLEMENT_MODULE(FLiberaRuntimeCoreModule, LiberaRuntimeCore)
