#include "LiberaGraphics.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "RenderUtils.h"
#include "RHI.h"
#include <string>

bool LiberaWithoutGraphics()
{
    static const auto answer = GUsingNullRHI || !FApp::CanEverRender();
    return answer;
}

void LiberaWarnOfEmptyValues(const liberafx::SpawnableHost& host, const UObject& package)
{
    check(IsInGameThread());
    if (!LiberaWithoutGraphics()) return;
    static auto told = TSet<FString>{};
    auto known = false;
    told.Add(package.GetPathName(), &known);
    if (known) return;
    const auto warning = host.noGraphicsWarning();
    if (!warning.empty()) UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: %s"), *package.GetName(), UTF8_TO_TCHAR(warning.c_str()));
}

// Unreal's own feature level, not LIBERA FX's: below SM5 the mobile renderer draws.
static auto EngineLevel(const UWorld* world) -> ERHIFeatureLevel::Type
{
    return world ? world->GetFeatureLevel() : ERHIFeatureLevel::Type(GMaxRHIFeatureLevel);
}

bool LiberaRunsGpuPrograms(const UWorld* world) { return EngineLevel(world) >= ERHIFeatureLevel::SM5; }

void LiberaWarnOfGpuPartsLeftOut(const UObject& package, bool particles, bool fluids)
{
    check(IsInGameThread());
    if (!particles && !fluids) return;
    static auto told = TSet<FString>{};
    auto known = false;
    told.Add(package.GetPathName(), &known);
    if (known) return;
    UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: its %s do not play. They need Shader Model 5, and this game runs with the mobile renderer. The other parts of the effect play."),
        *package.GetName(), particles && fluids ? TEXT("GPU particles and fluids") : particles ? TEXT("GPU particles") : TEXT("fluids"));
}

std::string LiberaRendererId(const UWorld* world)
{
    const auto level = EngineLevel(world);
    if (level < ERHIFeatureLevel::SM5) return "mobile";
    return IsForwardShadingEnabled(GetFeatureLevelShaderPlatform(level)) ? "forward" : "deferred";
}

liberafx::Result LiberaReportRenderer(liberafx::SpawnableHost& host, const UWorld* world, const UObject& package)
{
    check(IsInGameThread());
    if (LiberaWithoutGraphics()) return liberafx::Result::Ok;
    if (const auto result = host.setRenderer(LiberaRendererId(world)); result != liberafx::Result::Ok) return result;
    if (const auto warning = host.rendererWarning(true); !warning.empty())
    {
        static auto told = TSet<FString>{};
        auto known = false;
        told.Add(package.GetPathName(), &known);
        if (!known) UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: %s"), *package.GetName(), UTF8_TO_TCHAR(warning.c_str()));
    }
    return liberafx::Result::Ok;
}
