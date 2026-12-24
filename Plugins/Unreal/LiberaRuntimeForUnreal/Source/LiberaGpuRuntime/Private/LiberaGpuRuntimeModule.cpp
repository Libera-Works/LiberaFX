#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"
#include "LiberaGpuDeferredRetirement.h"
#include "LiberaProjectShaders.h"
#include "Render/LiberaWaterExtent.h"
#include "Misc/CoreDelegates.h"
#include "RenderingThread.h"

class FLiberaGpuRuntimeModule final : public IModuleInterface
{
public:
    // Scene handles and fence-retiring owners can outlive a PIE stop. A
    // standard hot reload must abandon, not unload, the code owning them.
    bool SupportsDynamicReloading() override { return false; }

    void StartupModule() override
    {
        auto plugin = IPluginManager::Get().FindPlugin(TEXT("LiberaRuntimeForUnreal"));
        if (plugin)
            AddShaderSourceDirectoryMapping(TEXT("/LiberaGpu"), FPaths::Combine(plugin->GetBaseDir(), TEXT("Shaders")));
        LiberaMapProjectShaders(); // #300
        retirementHook = FCoreDelegates::OnEndFrameRT.AddStatic(&LiberaGpuPrivate::pollRetirements);
    }

    void ShutdownModule() override
    {
        const auto handle = retirementHook;
        ENQUEUE_RENDER_COMMAND(LiberaGpuRetirementShutdown)(
            [handle](FRHICommandListImmediate&)
            {
                FCoreDelegates::OnEndFrameRT.Remove(handle);
                LiberaGpuPrivate::shutdownRetirements();
                LiberaWaterExtent::Shutdown();
            });
        FlushRenderingCommands(); // Module callback lifetime only; NOT GPU completion.
    }
private:
    FDelegateHandle retirementHook;
};

IMPLEMENT_MODULE(FLiberaGpuRuntimeModule, LiberaGpuRuntime)
