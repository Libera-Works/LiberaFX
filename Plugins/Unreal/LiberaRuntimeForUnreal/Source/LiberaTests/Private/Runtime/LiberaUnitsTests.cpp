#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/IConsoleManager.h"
#include "LiberaTestShaders.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/DecalComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"

// #162 decal size (docs/design/units.md): units-decal.lfxp is a ground glow (Tests/DecalFixtures.cs), a Direct
// Decal Renderer with a constant Render Graph size in metres ("decal x y z" in units.txt). The decal box's columns are
// lengths, so the basis multiplies them by 100 exactly once (CanonicalDrawTransform): the engine decal's half size is
// (y, x, z) x 50 cm (Unreal projects along the box's -Y, local Y follows its X). A conjugation drew it 100x too small.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaUnitsDecalTest, "Libera.Runtime.DecalUnits",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaUnitsDecalTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaUnitsFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaUnitsFixtures"));
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read units.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("units.txt")))) ||
        !TestTrue(TEXT("Read units-decal.lfxp"),
            FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("units-decal.lfxp")))))
        return false;
    TArray<double> size;
    for (const auto& line : lines)
    {
        TArray<FString> parts;
        line.ParseIntoArrayWS(parts);
        if (parts.Num() == 4 && parts[0] == TEXT("decal"))
            for (auto index = 1; index < 4; ++index) size.Add(FCString::Atod(*parts[index]));
    }
    if (!TestEqual(TEXT("units.txt names the decal size"), size.Num(), 3)) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept units-decal.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(FVector(300, -200, 50));
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    ON_SCOPE_EXIT { effect->Stop(); };
    for (auto frame = 1; frame <= 10; ++frame)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation(); // #518: the editor shows a decal when its shaders are there
    }
    TArray<UDecalComponent*> decals;
    actor->GetComponents<UDecalComponent>(decals);
    decals.RemoveAll([](const UDecalComponent* decal) { return !decal || !decal->IsVisible(); });
    if (!TestEqual(TEXT("One visible engine decal"), decals.Num(), 1)) return false;
    const auto expected = FVector(size[1], size[2], size[0]) * 50; // depth, length, width
    const auto actual = decals[0]->DecalSize;
    AddInfo(FString::Printf(TEXT("Decal half size %s cm, expected %s cm"), *actual.ToString(), *expected.ToString()));
    TestTrue(TEXT("The decal is its Render Graph size in metres (x 100 cm, once)"), actual.Equals(expected, 0.01));
    // Game I/O outputs back to the world: effect (1, 2, 3) m relative to the origin O is O + (300, 100, 200) cm; a
    // vector only turns and scales; a transform's translation gets O and its rotation turns with the axes.
    const auto origin = effect->EffectOriginHost();
    AddInfo(FString::Printf(TEXT("Effect origin %s cm"), *origin.ToString()));
    TestTrue(TEXT("An effect position is an Unreal world location"),
        effect->EffectLocationToWorld(FVector(1, 2, 3)).Equals(origin + FVector(300, 100, 200), 1e-6));
    TArray<double> converted;
    TestEqual(TEXT("Convert a vector"), effect->ConvertEffectToWorld(ELiberaSpatialValueKind::Vector, {1, 2, 3}, converted),
        ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("A vector has no origin"), converted.Num() == 3 && FVector(converted[0], converted[1], converted[2]).Equals(
        FVector(300, 100, 200), 1e-6));
    TestEqual(TEXT("Convert a transform"), effect->ConvertEffectToWorld(ELiberaSpatialValueKind::Transform,
        {1, 0, 0, 1, 0, 1, 0, 2, 0, 0, 1, 3, 0, 0, 0, 1}, converted), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("A transform's translation is a world location"), converted.Num() == 16 &&
        FVector(converted[3], converted[7], converted[11]).Equals(origin + FVector(300, 100, 200), 1e-6) && converted[0] == 1 &&
        converted[5] == 1 && converted[10] == 1);
    // #375: effect forward turned by the effect's quaternion is Unreal's forward turned by Unreal's.
    const auto turn = FQuat(FVector(0.36, -0.48, 0.8), 1.1); // read as effect x, y, z, w
    const auto turned = turn.RotateVector(FVector(0, 0, 1)); // the product formula is the same in either handedness
    TestEqual(TEXT("Convert a rotation"), effect->ConvertEffectToWorld(ELiberaSpatialValueKind::Rotation,
        {turn.X, turn.Y, turn.Z, turn.W}, converted), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("A rotation turns Unreal's forward where the effect's turns its own"), converted.Num() == 4 &&
        FQuat(converted[0], converted[1], converted[2], converted[3]).RotateVector(FVector::ForwardVector).Equals(
            FVector(turned.Z, turned.X, turned.Y), 1e-6));
    TestEqual(TEXT("Convert a length"), effect->ConvertEffectToWorld(ELiberaSpatialValueKind::Length, {0.25}, converted),
        ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("A length is in cm"), converted.Num() == 1 && FMath::IsNearlyEqual(converted[0], 25.0, 1e-9));
    TestEqual(TEXT("A wrong width is refused"), effect->ConvertEffectToWorld(ELiberaSpatialValueKind::Position, {1, 2},
        converted), ELiberaRuntimeResult::InvalidArgument);
    return !HasAnyErrors();
}
#endif
