#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/LiberaPointSourceComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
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

// #193 One effect hangs the chain of every lamp in the world, same expectations as Unity's LiberaSharedChainsVerification
// and Godot's shared_chains_smoke. Three actors publish their chain (Libera Point Source, attribute InvMass) under one
// shared name; particles show where the effect's Constrain Points put the points. A lamp moves: its hook follows. A lamp is
// destroyed: its points read Alive 0 (size 0) during the grace, then they are gone; the other chains hang on.
// Fixtures: `LiberaFx.Tests --shared-chains-fixtures <dir>`, passed as -LiberaSharedChainsFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSharedChainsTest, "Libera.Runtime.SharedChains",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaSharedChains
{
struct FLamp
{
    FString Name;
    FVector Hook; // Libera metres, Y up
    AActor *Actor = nullptr;
    ULiberaPointSourceComponent *Source = nullptr;
    double Lowest = 0; // the lowest point seen, below the hook
};

// Libera (x right, y up, z forward) metres → Unreal (x forward, y right, z up) centimetres.
FVector ToEngine(const FVector &libera)
{
    return FVector(libera.Z, libera.X, libera.Y) * 100;
}
} // namespace LiberaSharedChains

bool FLiberaSharedChainsTest::RunTest(const FString &)
{
    using namespace LiberaSharedChains;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSharedChainsFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSharedChainsFixtures"));
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read shared-chains.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("shared-chains.txt")))) ||
        !TestTrue(TEXT("Read shared-chains.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("shared-chains.lfxp")))))
        return false;
    FGuid system;
    FString sharedName, moved, removed;
    FVector move = FVector::ZeroVector;
    auto points = 0;
    double spacing = 0, size = 0, tolerance = 0;
    TArray<FLamp> lamps;
    const auto vector = [](const TArray<FString> &words) {
        return FVector(FCString::Atod(*words[2]), FCString::Atod(*words[3]), FCString::Atod(*words[4]));
    };
    for (const auto &line : lines)
    {
        TArray<FString> words;
        line.ParseIntoArrayWS(words);
        if (words.Num() == 2 && words[0] == TEXT("system")) FGuid::Parse(words[1], system);
        else if (words.Num() == 2 && words[0] == TEXT("name")) sharedName = words[1];
        else if (words.Num() == 2 && words[0] == TEXT("remove")) removed = words[1];
        else if (words.Num() == 2 && words[0] == TEXT("points")) points = FCString::Atoi(*words[1]);
        else if (words.Num() == 2 && words[0] == TEXT("spacing")) spacing = FCString::Atod(*words[1]);
        else if (words.Num() == 2 && words[0] == TEXT("size")) size = FCString::Atod(*words[1]);
        else if (words.Num() == 2 && words[0] == TEXT("tolerance")) tolerance = FCString::Atod(*words[1]);
        else if (words.Num() == 5 && words[0] == TEXT("lamp"))
        {
            auto &lamp = lamps.AddDefaulted_GetRef();
            lamp.Name = words[1];
            lamp.Hook = vector(words);
        }
        else if (words.Num() == 5 && words[0] == TEXT("move"))
        {
            moved = words[1];
            move = vector(words);
        }
    }
    const auto named = [&](const FString &name) { return lamps.FindByPredicate([&](const FLamp &lamp) { return lamp.Name == name; }); };
    if (!TestTrue(TEXT("shared-chains.txt is complete"), system.IsValid() && !sharedName.IsEmpty() && lamps.Num() == 3 && named(moved) &&
                                                              named(removed) && points > 1 && spacing > 0 && size > 0 && tolerance > 0))
        return false;
    const auto reach = (points - 1) * spacing * 1.1; // no point is further from its hook

    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // The chains are a Direct Ribbon, which needs a camera: this world has no player.
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(ToEngine(FVector(0, 2, -10)));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    const auto started = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
    if (started != ELiberaRuntimeResult::Ok)
    {
        AddError(FString::Printf(TEXT("Effect prepare=%d play=%d: %s"), static_cast<int32>(prepared), static_cast<int32>(started), *effect->LastError));
        return false;
    }
    ON_SCOPE_EXIT
    {
        effect->Stop();
    };
    for (auto &lamp : lamps)
    {
        lamp.Actor = world->SpawnActor<AActor>();
        auto *base = NewObject<USceneComponent>(lamp.Actor);
        lamp.Actor->SetRootComponent(base);
        base->RegisterComponent();
        lamp.Actor->SetActorLocation(ToEngine(lamp.Hook));
        lamp.Source = NewObject<ULiberaPointSourceComponent>(lamp.Actor);
        lamp.Source->SharedName = sharedName;
        lamp.Source->SetupAttachment(base);
        lamp.Actor->AddInstanceComponent(lamp.Source);
        TArray<FVector4> mass;
        for (auto point = 0; point < points; ++point)
        {
            lamp.Source->LocalPoints.Add(ToEngine(FVector(point * spacing, 0, 0)));
            mass.Add(FVector4(point == 0 ? 0 : 1, 0, 0, 0));
        }
        lamp.Source->SetPointAttribute(TEXT("InvMass"), mass);
        lamp.Source->RegisterComponent();
    }

    // One frame, then every particle: within reach of one lamp's hook. hooks: the lamps with a particle at their hook;
    // present and gone: those with particles of full size and of size 0.
    TSet<FString> hooks, present, gone;
    auto played = 0;
    const auto tick = [&](bool strict) {
        ++played;
        for (auto &lamp : lamps)
            if (lamp.Source) lamp.Source->TickComponent(1.0f / 60, LEVELTICK_All, &lamp.Source->PrimaryComponentTick);
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
        hooks.Reset();
        present.Reset();
        gone.Reset();
        uint32 count = 0;
        if (!TestEqual(TEXT("Read the particle count"), effect->ReadCpuParticleCount(system, count), ELiberaRuntimeResult::Ok)) return false;
        for (uint32 index = 0; index < count; ++index)
        {
            uint64 id = 0;
            double x, y, z, r, g, b, a, sx, sy;
            if (!TestEqual(TEXT("Read a particle"), effect->ReadCpuParticleAt(system, index, id, x, y, z, r, g, b, a, sx, sy), ELiberaRuntimeResult::Ok))
                return false;
            const auto at = FVector(x, y, z);
            auto *lamp = lamps.FindByPredicate([&](const FLamp &item) { return FVector::Dist(at, item.Hook) < reach; });
            if (!lamp)
            {
                // A place no point holds (before the lamps publish, after a lamp's grace) reads the origin and Alive 0.
                if (!strict || (at.IsNearlyZero(1e-6) && sx < 1e-6)) continue;
                AddError(FString::Printf(TEXT("The point at %s (size %f) hangs from no hook, frame %d"), *at.ToString(), sx, played));
                return false;
            }
            (FMath::Abs(sx - size) < 1e-5 ? present : gone).Add(lamp->Name);
            if (FVector::Dist(at, lamp->Hook) < tolerance) hooks.Add(lamp->Name);
            lamp->Lowest = FMath::Max(lamp->Lowest, lamp->Hook.Y - at.Y);
        }
        return true;
    };
    for (auto frame = 0; frame < 60; ++frame)
        if (!tick(true)) return false;
    TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);
    for (const auto &lamp : lamps)
    {
        AddInfo(FString::Printf(TEXT("Lamp %s hung %.3f m below its hook"), *lamp.Name, lamp.Lowest));
        TestTrue(FString::Printf(TEXT("Lamp %s: the hook stays"), *lamp.Name), hooks.Contains(lamp.Name));
        TestTrue(FString::Printf(TEXT("Lamp %s: the chain falls from it"), *lamp.Name), lamp.Lowest > .5 * (points - 1) * spacing);
    }

    // One lamp moves, one goes. The particles of the old hook live on for a moment.
    named(moved)->Hook += move;
    named(moved)->Actor->SetActorLocation(ToEngine(named(moved)->Hook));
    named(removed)->Source = nullptr;
    named(removed)->Actor->Destroy();
    for (auto frame = 0; frame < 30; ++frame)
        if (!tick(false)) return false;
    if (!tick(true)) return false;
    TestTrue(TEXT("The hook follows its lamp"), hooks.Contains(moved));
    TestTrue(TEXT("The points of the lamp that went read Alive 0 (size 0) during the grace"), gone.Num() == 1 && gone.Contains(removed));
    TestTrue(TEXT("The others hang on"), present.Num() == 2 && !present.Contains(removed));
    for (auto frame = 0; frame < 150; ++frame)
        if (!tick(true)) return false;
    TestTrue(TEXT("After the grace they are gone"), gone.IsEmpty() && present.Num() == 2 && !present.Contains(removed));
    return true;
}
#endif
