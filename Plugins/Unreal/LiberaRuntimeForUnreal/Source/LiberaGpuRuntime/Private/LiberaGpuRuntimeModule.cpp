#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"
#include "LiberaGpuCopies.h"
#include "LiberaProjectShaders.h"
#include "Render/LiberaWaterExtent.h"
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
    }

    void ShutdownModule() override
    {
        ENQUEUE_RENDER_COMMAND(LiberaGpuShutdown)([](FRHICommandListImmediate&) 
        {
            LiberaWaterExtent::Shutdown();
            LiberaGpuCopies::Shutdown();
        });
        FlushRenderingCommands();
    }
};

IMPLEMENT_MODULE(FLiberaGpuRuntimeModule, LiberaGpuRuntime)
