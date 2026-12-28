#include "LiberaQualityLibrary.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Render/LiberaFakeLights.h"
#include "SceneInterface.h"
#include "Transport/LiberaQualityContext.h"

namespace
{
FAutoConsoleCommand CmdLiberaFakeLightResolution(TEXT("libera.FakeLightResolution"),
    TEXT("LIBERA FX: the size in which each view adds up the fake lights: 0 automatic, else 1, 0.5, 0.33 or 0.25 of the view."),
    FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& arguments)
    {
        if (arguments.Num() == 1 && arguments[0].IsNumeric()) LiberaFakeLights::SetResolution(FCString::Atod(*arguments[0]));
    }));
}

void ULiberaQualityLibrary::SetLiberaQualityTier(int32 Tier)
{
    ::SetLiberaQualityTier(Tier);
}

int32 ULiberaQualityLibrary::GetLiberaQualityTier()
{
    return ::GetLiberaQualityTier();
}

void ULiberaQualityLibrary::SetFakeLightResolution(double Resolution)
{
    LiberaFakeLights::SetResolution(Resolution);
}

double ULiberaQualityLibrary::GetFakeLightResolution()
{
    return LiberaFakeLights::Resolution();
}

double ULiberaQualityLibrary::GetUsedFakeLightResolution(const UObject* WorldContextObject, int32 PlayerIndex)
{
    const auto* game = UGameplayStatics::GetGameInstance(WorldContextObject);
    const auto* player = game && PlayerIndex >= 0 && PlayerIndex < game->GetNumLocalPlayers() ? game->GetLocalPlayerByIndex(PlayerIndex) : nullptr;
    const auto* world = player ? player->GetWorld() : nullptr;
    return world && world->Scene ? LiberaFakeLights::UsedResolution(world->Scene, player->GetControllerId()) : 0.0;
}
