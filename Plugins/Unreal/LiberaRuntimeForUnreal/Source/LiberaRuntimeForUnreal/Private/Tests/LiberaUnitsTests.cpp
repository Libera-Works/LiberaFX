#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/IConsoleManager.h"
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

// #162 units (docs/design/units.md) with Unreal's own basis (cm, Z up, effect X/Y/Z = Unreal Y/Z/X). The fixture
// (-LiberaUnitsFixtures=<dir>, `CommentImageSmokeTests --units-fixtures <dir>`) is units.lfxp and units.txt. The effect
// plays on an actor with scale 2 that moves along effect +X (Unreal +Y) at 1 m/s from 2 m; after 60 frames of 1/60 s:
//  - each Probe particle's Field readings (its colour) match units.txt, which Core produced under the Unity and Unreal
//    bases: the actor's position and scale reach the Field in metres;
//  - the drawn sprites (the CPU sprite primitive's measured box) sit around effect x = 6 m (600 cm along Unreal Y) and
//    are Size x camera distance x 0.05 m: the camera, positions and owner scale are each converted exactly once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaUnitsTest, "Libera.Runtime.Units",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaUnitsTest::RunTest(const FString&)
{
    // The drawn sprites' box is checked on the CPU path: this run renders no frame, so on the GPU sprite path (#151)
    // the sprites, whose Size here follows the camera, would never be drawn or measured. The CPU-on-GPU parity test
    // covers the same quads on the GPU.
    auto* gpuSprites = IConsoleManager::Get().FindConsoleVariable(TEXT("Libera.CpuSprites.Gpu"));
    const auto gpuSpritesBefore = gpuSprites ? gpuSprites->GetInt() : 1;
    if (gpuSprites) gpuSprites->Set(0, ECVF_SetByCode);
    ON_SCOPE_EXIT { if (gpuSprites) gpuSprites->Set(gpuSpritesBefore, ECVF_SetByCode); };
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaUnitsFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaUnitsFixtures"));
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read units.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("units.txt")))) ||
        !TestTrue(TEXT("Read units.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("units.lfxp")))))
        return false;
    FGuid system;
    TArray<double> owner, camera;
    TArray<TArray<double>> probes;
    for (const auto& line : lines)
    {
        TArray<FString> parts;
        line.ParseIntoArrayWS(parts);
        if (parts.Num() < 2) continue;
        TArray<double> values;
        for (auto index = 1; index < parts.Num(); ++index) values.Add(FCString::Atod(*parts[index]));
        if (parts[0] == TEXT("system")) FGuid::Parse(parts[1], system);
        else if (parts[0] == TEXT("owner")) owner = values;
        else if (parts[0] == TEXT("camera")) camera = values;
        else if (parts[0] == TEXT("probe")) probes.Add(values);
    }
    if (!TestTrue(TEXT("units.txt names the system, owner, camera and two probes"),
            system.IsValid() && owner.Num() == 4 && camera.Num() == 4 && probes.Num() == 2))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept units.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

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
    // Effect (x, y, z) metres is Unreal (z, x, y) x 100 cm.
    const auto toHost = [](double x, double y, double z) { return FVector(z, x, y) * 100; };
    const auto start = owner[0], speed = owner[1], scale = owner[2];
    const auto frames = static_cast<int32>(owner[3]);
    // The camera at effect (6, 0, -20) m looking along effect +Z (Unreal +X, a camera's default forward).
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* cameraComponent = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(cameraComponent);
    cameraComponent->RegisterComponent();
    cameraActor->SetActorLocation(toHost(camera[0], camera[1], camera[2]));
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(toHost(start, 0, 0));
    actor->SetActorScale3D(FVector(scale));
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    effect->EffectCameraOverride = cameraComponent;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(TEXT("Unreal's default basis is 100 units per metre"), effect->HostUnitsPerMetre, 100.0) ||
        !TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok))
        return false;
    ON_SCOPE_EXIT { effect->Stop(); };
    for (auto frame = 1; frame <= frames; ++frame)
    {
        actor->SetActorLocation(toHost(start + speed * frame / 60.0, 0, 0));
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
    }
    const auto deadline = FPlatformTime::Seconds() + 300;
    while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
    {
        GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
        FPlatformProcess::Sleep(0.01f);
    }
    // Field readings: the particle colour, as Core gives it under both bases.
    uint32 count = 0;
    if (!TestEqual(TEXT("Probe count reads"), effect->ReadCpuParticleCount(system, count), ELiberaRuntimeResult::Ok) ||
        !TestEqual(TEXT("Both Probe particles live"), static_cast<int32>(count), probes.Num()))
        return false;
    auto particleSize = 0.0;
    for (uint32 index = 0; index < count; ++index)
    {
        uint64 id = 0;
        double x, y, z, r, g, b, a, sx, sy;
        if (!TestEqual(TEXT("Probe reads"), effect->ReadCpuParticleAt(system, index, id, x, y, z, r, g, b, a, sx, sy),
                ELiberaRuntimeResult::Ok))
            return false;
        const double reading[4] = {r, g, b, a};
        const auto& expected = probes[static_cast<int32>(index)];
        auto same = true;
        for (auto lane = 0; lane < 4; ++lane) same &= FMath::Abs(reading[lane] - expected[lane]) < 2e-3;
        AddInfo(FString::Printf(TEXT("Probe %u: %f %f %f %f, expected %f %f %f %f"), index, r, g, b, a, expected[0], expected[1],
            expected[2], expected[3]));
        TestTrue(*FString::Printf(TEXT("Probe %u: the Field reads the actor's position and scale in metres"), index), same);
        particleSize = sy;
    }
    // The drawn sprites: the CPU sprite primitive's measured box (Auto bounds, padding 0), cm -> metres.
    TArray<FLiberaNativePrimitiveSortInfo> primitives;
    effect->GetNativePrimitiveSortInfo(primitives);
    const auto* sprite = primitives.FindByPredicate([](const auto& primitive) { return primitive.Kind == TEXT("cpuSprite"); });
    if (!TestNotNull(TEXT("A CPU sprite primitive"), sprite)) return false;
    const auto centre = sprite->MeasuredBounds.Origin / 100, extent = sprite->MeasuredBounds.BoxExtent / 100;
    const auto distance = FMath::Sqrt(1 + camera[2] * camera[2]); // each particle 1 m off the camera's x, 20 m ahead
    const auto size = particleSize * distance * camera[3];
    const auto ratio = extent.Z / size; // effect Y (up) is Unreal Z
    AddInfo(FString::Printf(TEXT("Sprite box centre %s m, half size %s m; expected size %f m, ratio %f"), *centre.ToString(),
        *extent.ToString(), size, ratio));
    // Effect (6, 0, 0) m is Unreal (0, 6, 0) m.
    TestTrue(TEXT("The particles are drawn around effect x = 6 m (owner at 3 m, scale 2)"),
        FMath::Abs(centre.Y - 6) < 0.05 && FMath::Abs(centre.X) < 0.05 && FMath::Abs(centre.Z) < 0.05);
    TestTrue(TEXT("The particles are 2 m apart (1 m local spacing x actor scale 2)"),
        extent.Y > 1 && extent.Y < 1 + 0.75 * size);
    TestTrue(TEXT("The sprites are Size x camera distance x 0.05 in metres"), ratio > 0.45 && ratio < 0.75);
    return !HasAnyErrors();
}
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
