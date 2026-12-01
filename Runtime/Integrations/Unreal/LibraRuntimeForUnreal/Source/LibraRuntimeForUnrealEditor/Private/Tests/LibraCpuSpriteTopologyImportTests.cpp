#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "LibraSpawnableFactory.h"
#include "LibraSpawnableAsset.h"
#include "LibraEffectComponent.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuSpriteTopologyImportTest,
    "Libra.Runtime.Private.CpuSpriteTopologyAuthorImport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuSpriteTopologyImportTest::RunTest(const FString&)
{
    auto file = FString{};
    auto materialPath = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuSpriteTopologyFixtureFile="), file) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuSpriteTopologyMaterial="), materialPath))
    {
        AddWarning(TEXT("SKIPPED: supply a compiler-produced LFSA16 file and isolated Sprite material."));
        return true;
    }
    auto bytes = TArray<uint8>{};
    auto* material = LoadObject<UMaterialInterface>(nullptr, *materialPath);
    const auto fileSize = IFileManager::Get().FileSize(*file);
    if (!TestTrue(TEXT("Fixture size is within the UE asset limit"),
            fileSize > 0 && fileSize <= ULibraSpawnableAsset::MaximumPackageBytes) ||
        !TestTrue(TEXT("Read the explicitly selected LFSA16 file"), FFileHelper::LoadFileToArray(bytes, *file)) ||
        !TestTrue(TEXT("Fixture is LFXP16"), bytes.Num() >= 6 &&
            FMemory::Memcmp(bytes.GetData(), "LFXP", 4) == 0 && bytes[4] == 16 && bytes[5] == 0) ||
        !TestNotNull(TEXT("Isolated Sprite material"), material) || !GEngine)
    {
        return false;
    }
    auto* factory = NewObject<ULibraSpawnableFactory>();
    if (!TestNotNull(TEXT("Ordinary package factory"), factory) ||
        !TestTrue(TEXT("Factory accepts compiler-produced carrier"), factory->FactoryCanImport(file)))
    {
        return false;
    }
    auto cancelled = false;
    auto* asset = Cast<ULibraSpawnableAsset>(factory->FactoryCreateFile(
        ULibraSpawnableAsset::StaticClass(), GetTransientPackage(), MakeUniqueObjectName(
            GetTransientPackage(), ULibraSpawnableAsset::StaticClass(), TEXT("LibraSpriteTopologyFixture")),
        RF_Transient, file, nullptr, nullptr, cancelled));
    if (!TestFalse(TEXT("Import was not cancelled"), cancelled) ||
        !TestNotNull(TEXT("Factory creates transient package asset"), asset) ||
        !TestEqual(TEXT("Factory retains every source byte"), asset->GetPackageBytes().Num(), bytes.Num()) ||
        !TestTrue(TEXT("Factory retains exact source bytes"),
            FMemory::Memcmp(asset->GetPackageBytes().GetData(), bytes.GetData(), bytes.Num()) == 0))
    {
        return false;
    }
    auto keys = TArray<FLibraPackageResourceOverride>{};
    auto error = FString{};
    if (!TestTrue(TEXT("Imported package exposes resource keys"), asset->GetPackageResourceKeys(keys, error)))
    {
        return false;
    }
    auto materialKey = FString{};
    for (const auto& key : keys)
    {
        if (key.Kind == ELibraPackageResourceKind::Material &&
            (key.Identity == TEXT("builtin:cpu-particle-alpha") ||
             key.Identity == TEXT("builtin:cpu-particle-additive")))
        {
            if (!TestTrue(TEXT("One Sprite material identity"), materialKey.IsEmpty()))
            {
                return false;
            }
            materialKey = key.Identity;
        }
    }
    if (!TestFalse(TEXT("Sprite material identity exists"), materialKey.IsEmpty()) ||
        !TestTrue(TEXT("Bind the explicitly selected material"),
            asset->SetResourceOverride(materialKey, ELibraPackageResourceKind::Material, material, error)))
    {
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };
    auto* actor = world->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Isolated actor"), actor))
    {
        return false;
    }
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = asset;
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(TEXT("Root plays imported LFSA16"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        AddError(FString::Printf(TEXT("Private playback error: %s"), *effect->LastError));
        return false;
    }
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    auto logical = int32{}, primitives = int32{}, opaque = int32{}, batches = int32{};
    auto live = int32{}, allocated = int32{};
    auto submitted = uint64{};
    effect->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, live, allocated, submitted);
    TestEqual(TEXT("Root advance succeeds"), effect->LastResult, ELibraRuntimeResult::Ok);
    TestEqual(TEXT("One logical Sprite"), logical, 1);
    TestEqual(TEXT("One CPU Sprite batch"), batches, 1);
    TestTrue(TEXT("Fixture produces a live submitted particle"), live > 0 && submitted > 0);
    auto components = TArray<UInstancedStaticMeshComponent*>{};
    actor->GetComponents(components);
    TestEqual(TEXT("No per-particle instanced mesh components"), components.Num(), 0);
    effect->Stop();
    TestEqual(TEXT("Root stops"), effect->LastResult, ELibraRuntimeResult::Ok);
    TestEqual(TEXT("Stop retires the native primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    return true;
}

#endif
