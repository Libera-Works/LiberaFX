#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"
#include "LibraGpuDeferredRetirement.h"
#include "LibraGpuRibbonApprovalRegistry.h"
#include "LibraPrivateCpuRibbonSceneInternal.h"
#include "Misc/CoreDelegates.h"
#include "RenderingThread.h"

class FLibraGpuRuntimeModule final : public IModuleInterface
{
public:
    // Scene handles and fence-retiring owners can outlive a PIE stop. A
    // standard hot reload must abandon, not unload, the code owning them.
    bool SupportsDynamicReloading() override { return false; }

    void StartupModule() override
    {
        auto plugin = IPluginManager::Get().FindPlugin(TEXT("LibraRuntimeForUnreal"));
        if (plugin)
            AddShaderSourceDirectoryMapping(TEXT("/LibraGpu"), FPaths::Combine(plugin->GetBaseDir(), TEXT("Shaders")));
        retirementHook = FCoreDelegates::OnEndFrameRT.AddStatic(&LibraGpuPrivate::pollRetirements);
        LibraCpuDirect::startup();
        LibraGpuPrivate::startupRibbonApprovals();
    }

    void ShutdownModule() override
    {
        LibraCpuDirect::shutdown();
        LibraGpuPrivate::shutdownRibbonApprovals();
        const auto handle = retirementHook;
        ENQUEUE_RENDER_COMMAND(LibraGpuRetirementShutdown)(
            [handle](FRHICommandListImmediate&)
            {
                FCoreDelegates::OnEndFrameRT.Remove(handle);
                LibraGpuPrivate::shutdownRetirements();
            });
        FlushRenderingCommands(); // Module callback lifetime only; NOT GPU completion.
    }
private:
    FDelegateHandle retirementHook;
};

IMPLEMENT_MODULE(FLibraGpuRuntimeModule, LibraGpuRuntime)
