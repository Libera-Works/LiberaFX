#include "LiberaGraphics.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "Misc/App.h"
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
