#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectComponent.h"
#include "LiberaFinishTestListener.h"
#include "LiberaSpawnableAsset.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "RenderingThread.h"

// The scene of Libera.Runtime.GameApi: one effect in a world of its own, and the game that listens to it.
namespace LiberaGameApiTest
{
constexpr auto kLbStep = 1.0 / 60;
constexpr auto kLbOk = ELiberaRuntimeResult::Ok;

struct FGameScene
{
    FAutomationTestBase& Test;
    UWorld* World = nullptr;
    AActor* Actor = nullptr;
    ULiberaEffectComponent* Effect = nullptr;
    ULiberaFinishTestListener* Listener = nullptr;

    bool Check(bool condition, const TCHAR* what) { return Test.TestTrue(what, condition); }

    ULiberaSpawnableAsset* Read(const FString& file, bool manualEnd = false)
    {
        TArray<uint8> bytes;
        if (!Test.TestTrue(*FString::Printf(TEXT("Read %s"), *file), FFileHelper::LoadFileToArray(bytes, *file))) return nullptr;
        if (manualEnd) bytes[28] = 0; // root GPU particles need a manually ended root, as in the Point Set GPU test
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        return Test.TestEqual(TEXT("Accept the package"), asset->SetPackageBytes(bytes), kLbOk) ? asset : nullptr;
    }

    void Place(ULiberaSpawnableAsset* asset)
    {
        if (Actor) Actor->Destroy();
        Actor = World->SpawnActor<AActor>();
        Effect = NewObject<ULiberaEffectComponent>(Actor);
        Effect->bAutoPlay = false;
        Effect->bUseSharedSimulation = false; // the test gives every step
        Effect->Package = asset;
        Listener = NewObject<ULiberaFinishTestListener>(Actor);
        Effect->OnSignal.AddDynamic(Listener, &ULiberaFinishTestListener::Hear);
        Effect->OnPropertyChanged.AddDynamic(Listener, &ULiberaFinishTestListener::HearProperty);
        Effect->OnError.AddDynamic(Listener, &ULiberaFinishTestListener::HearError);
        Actor->SetRootComponent(Effect);
        Effect->RegisterComponent();
    }

    bool Play() { return Test.TestEqual(*FString::Printf(TEXT("Play %s"), *Effect->LastError), Effect->Play(), kLbOk); }

    void Step(int32 count = 1)
    {
        for (auto index = 0; index < count; ++index)
        {
            // As the engine: a component whose tick is off gets none.
            if (Effect->IsComponentTickEnabled())
                Effect->TickComponent(static_cast<float>(kLbStep), LEVELTICK_All, &Effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, static_cast<float>(kLbStep));
            FlushRenderingCommands();
        }
    }
};

// LiberaGameApiNameTests.cpp
void TakesNames(FGameScene& scene, ULiberaSpawnableAsset* asset);
// LiberaGameApiSignalTests.cpp
void BindsSignals(FGameScene& scene, ULiberaSpawnableAsset* asset);
void HearsParticles(FGameScene& scene, ULiberaSpawnableAsset* asset);
}
#endif
