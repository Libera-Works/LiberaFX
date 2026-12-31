#include "Modules/ModuleManager.h"

#include "LiberaLivePreviewParts.h"
#include "LiberaRenderTargets.h"
#include "Misc/CoreDelegates.h"

FLiberaLivePreviewParts& LiberaLivePreviewParts()
{
    static FLiberaLivePreviewParts parts;
    return parts;
}

class FLiberaRuntimeForUnrealModule final : public IModuleInterface
{
public:
    bool SupportsDynamicReloading() override { return false; }
    void StartupModule() override
    {
        engineInit = FCoreDelegates::GetOnPostEngineInit().AddStatic([]
        {
            // #589: the project's slots are in memory before the first effect plays. The editor, and so the cook, takes them at first use.
            if (!GIsEditor && !IsRunningCommandlet()) GetLiberaRenderTargetSlots();
        });
    }
    void ShutdownModule() override
    {
        FCoreDelegates::GetOnPostEngineInit().Remove(engineInit);
    }

private:
    FDelegateHandle engineInit;
};

IMPLEMENT_MODULE(FLiberaRuntimeForUnrealModule, LiberaRuntimeForUnreal)
